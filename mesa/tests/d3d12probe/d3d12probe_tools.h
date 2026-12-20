/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_tools.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -tools 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具、-gfx 与 -etw 组之后包含一次，不单独编译。用那里
 * 的判定（d12p_test、d12p_test_skip）、建设备与运行器（d12p_gfx_run_group：设备建在 11_0
 * 上，适配器最高只到核心级或给了 -core 时整组 SKIP 并写 reason=core_level）、缓冲的建法
 * （d12p_buffer_create）与能力的重查（d12p_devcaps、d12p_caps_line）。
 *
 * 本组记录抓帧与回放工具在 D3D12 运行时上能取的接口与能力：两项能力查询、四个工具接口的
 * 返回值、提交缓冲与堆的分配范围、应用特定驱动状态的数据块，并在运行时回答 RecreateAtTier=1
 * 时按 GPU 地址重建提交缓冲、堆与放置缓冲。本组不开窗口，不画任何东西。
 *
 * 七个子测试按次序运行，前一个的结果不决定后一个是否运行：
 *   tools_caps     查 D3D12_FEATURE_D3D12_OPTIONS20 与 APPLICATION_SPECIFIC_DRIVER_STATE，
 *                  只记录返回值与取值，恒 PASS。
 *   tools_ifaces   设备上取 ID3D12DeviceTools 与 ID3D12DeviceTools1，D3D12GetInterface 取
 *                  ID3D12Tools1，提交缓冲上取 ID3D12PageableTools 并调 GetAllocation，
 *                  与 GetGPUVirtualAddress 比较，只记录，恒 PASS。
 *   tools_asds     取应用特定驱动状态的数据块与状态并记录。能力报不支持时 SKIP
 *                  reason=asds_not_supported；支持时数据块的匹配标识核对为兼容、状态为
 *                  NOT_SPECIFIED 才 PASS。
 *   tools_asds_set 能力报支持时起三个子进程（-toolschild），在建设备之前交回同一数据块、
 *                  GUID 不同的数据块或不交，新设备上的状态依次为 USED、IGNORED、
 *                  NOT_SPECIFIED 才 PASS；交回失败（要开发者模式）时 SKIP
 *                  reason=developer_mode。
 *   tools_recreate RecreateAtTier 不是 1 时 SKIP reason=recreate_at_tier_0；是 1 时释放第一
 *                  台设备，经 ID3D12DeviceFactory 与 ID3D12Tools1::ReserveGPUVARangesAtCreate
 *                  预留第一台设备上一个提交缓冲的分配范围，建第二台设备，在
 *                  SetNextAllocationAddress 之后建同样的缓冲，地址相同为 PASS。取工厂、
 *                  取工具接口、预留范围或建设备失败时 SKIP reason=developer_mode
 *                  hr=0x<返回值>：这几个调用只在开发者模式下成功。预留失败时原因里另写
 *                  object=ID3D12Tools1 与 call=ReserveGPUVARangesAtCreate。
 *   tools_recreate_heap  记录端建一个 64 KiB 的只放缓冲的默认堆，在偏移 0 上放一个同宽的
 *                  缓冲，经堆的 ID3D12PageableTools::GetAllocation 取堆的分配范围；回放端
 *                  预留这个范围，SetNextAllocationAddress 之后建同样的堆与放置缓冲。新堆的
 *                  分配范围起点与记录端相同、放置缓冲的 GPU 地址等于该起点、设备未移除为
 *                  PASS。SKIP 的原因与 tools_recreate 相同。
 *   tools_recreate_texheap  同样的记录与回放，堆改为只放非渲染目标、非深度模板的纹理，
 *                  堆上不放资源。只记录两端的 hr、分配范围起点与 same：这项子测试的作用是
 *                  在开发板上读出只放纹理的堆在 SetNextAllocationAddress 之后运行时是否按
 *                  给定地址建它，查询成功即 PASS。SKIP 的原因与 tools_recreate 相同。
 */
#ifndef D12PROBE_TOOLS_H
#define D12PROBE_TOOLS_H

#define D12P_TOOLS_TAG "D12P-TOOLS"

/* -tools：记录工具接口与按地址重建的结果 */
static int g_tools;

/* 按地址重建用的提交缓冲与堆的大小：取开发板实测的分配对齐 65536
 * （docs/d3d12/memory/heaps/testing.md）。堆的对齐交给运行时，64 KiB 的堆放得下这一个缓冲 */
#define D12P_TOOLS_BUF_BYTES 65536ull

/* 数据块前 32 字节写成十六进制，共 64 个字符加结尾的 0 */
#define D12P_TOOLS_HEAD_BYTES 32u

/* 本适配器的应用特定驱动状态：能力回答与 tools_asds 取到的数据块，供 tools_asds_set 交回。
 * 每个适配器在 tools_caps 里重置。数据块超过 D12P_TOOLS_BLOB_MAX 字节时只记大小：交给子进程
 * 的命令行装不下。 */
#define D12P_TOOLS_BLOB_MAX 64u
static int d12p_tools_asds_supported;
static unsigned char d12p_tools_blob[D12P_TOOLS_BLOB_MAX];
static size_t d12p_tools_blob_len;

/* tools_caps：两项能力查询。查不了的项只记录 hr，不判失败：类型 56 在未实现它的运行时
 * 上返回失败值，那不是驱动的问题。 */
static void
d12p_tools_caps(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS20 o20;
   D3D12_FEATURE_DATA_APPLICATION_SPECIFIC_DRIVER_STATE asds;
   HRESULT hr20, hrasds;

   memset(&o20, 0, sizeof(o20));
   memset(&asds, 0, sizeof(asds));
   hr20 = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS20, &o20, (UINT)sizeof(o20));
   hrasds = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_APPLICATION_SPECIFIC_DRIVER_STATE, &asds,
                                             (UINT)sizeof(asds));
   printf("%s a%u test=tools_caps opt20_hr=0x%08lx recreate_at_tier=%u asds_hr=0x%08lx asds_supported=%u\n",
          D12P_TOOLS_TAG, idx, (unsigned long)hr20, (unsigned)o20.RecreateAtTier, (unsigned long)hrasds,
          (unsigned)asds.Supported);
   d12p_tools_asds_supported = SUCCEEDED(hrasds) && asds.Supported;
   d12p_test("tools_caps", 1, "");
}

/* tools_ifaces：四个工具接口各打一个 hr；缓冲的分配范围与 GPU 地址一起打印。没有走到的
 * 步骤写 E_FAIL（0x80004005），便于分清是取接口、建缓冲还是取分配范围失败。 */
static void
d12p_tools_ifaces(unsigned idx, ID3D12Device *dev)
{
   ID3D12DeviceTools *dtools = NULL;
   ID3D12DeviceTools1 *dtools1 = NULL;
   ID3D12Tools1 *tools1 = NULL;
   ID3D12PageableTools *ptools = NULL;
   ID3D12Resource *res = NULL;
   D3D12_GPU_VIRTUAL_ADDRESS_RANGE alloc;
   UINT64 va = 0ull;
   HRESULT dt_hr, dt1_hr, gi_hr, pt_hr = E_FAIL, res_hr = E_FAIL, alloc_hr = E_FAIL;
   int same = 0;

   memset(&alloc, 0, sizeof(alloc));
   dt_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12DeviceTools, (void **)&dtools);
   if (SUCCEEDED(dt_hr) && dtools == NULL)
      dt_hr = E_NOINTERFACE;
   dt1_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12DeviceTools1, (void **)&dtools1);
   if (SUCCEEDED(dt1_hr) && dtools1 == NULL)
      dt1_hr = E_NOINTERFACE;
   gi_hr = D3D12GetInterface(&CLSID_D3D12Tools, &IID_ID3D12Tools1, (void **)&tools1);
   if (SUCCEEDED(gi_hr) && tools1 == NULL)
      gi_hr = E_NOINTERFACE;

   res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_TOOLS_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE, &res);
   if (SUCCEEDED(res_hr) && res != NULL) {
      pt_hr = res->lpVtbl->QueryInterface(res, &IID_ID3D12PageableTools, (void **)&ptools);
      if (SUCCEEDED(pt_hr) && ptools == NULL)
         pt_hr = E_NOINTERFACE;
   }
   if (SUCCEEDED(pt_hr) && ptools != NULL) {
      alloc_hr = ptools->lpVtbl->GetAllocation(ptools, &alloc);
      if (SUCCEEDED(alloc_hr) && res != NULL) {
         va = res->lpVtbl->GetGPUVirtualAddress(res);
         same = alloc.StartAddress == va;
      }
   }

   printf("%s a%u test=tools_ifaces device_tools_hr=0x%08lx device_tools1_hr=0x%08lx tools1_hr=0x%08lx "
          "pageable_tools_hr=0x%08lx buffer_hr=0x%08lx alloc_hr=0x%08lx va=0x%016llx "
          "alloc_start=0x%016llx alloc_size=%llu same=%d\n",
          D12P_TOOLS_TAG, idx, (unsigned long)dt_hr, (unsigned long)dt1_hr, (unsigned long)gi_hr,
          (unsigned long)pt_hr, (unsigned long)res_hr, (unsigned long)alloc_hr, (unsigned long long)va,
          (unsigned long long)alloc.StartAddress, (unsigned long long)alloc.SizeInBytes, same);

   if (ptools != NULL)
      ptools->lpVtbl->Release(ptools);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (tools1 != NULL)
      tools1->lpVtbl->Release(tools1);
   if (dtools1 != NULL)
      dtools1->lpVtbl->Release(dtools1);
   if (dtools != NULL)
      dtools->lpVtbl->Release(dtools);
   d12p_test("tools_ifaces", 1, "");
}

/* 数据块前 n 字节写成连续的十六进制；n 为 0 时写 "-" */
static void
d12p_tools_hex(const unsigned char *p, size_t n, char *out, size_t outsz)
{
   size_t used = 0;

   out[0] = '\0';
   if (p == NULL || n == 0) {
      snprintf(out, outsz, "-");
      return;
   }
   for (size_t i = 0; i < n && used + 3u <= outsz; i++)
      used += (size_t)snprintf(out + used, outsz - used, "%02x", p[i]);
}

/* tools_asds：取应用特定驱动状态的数据块与状态。取不到 ID3D12DeviceTools1 时数据块与状态
 * 都不发生，状态写 -1。能力回答不支持时只记录，打 SKIP reason=asds_not_supported。支持时
 * 判四项：取数据块成功；数据块至少有 32 字节的驱动匹配标识头；本进程没有交回过数据块，
 * 状态为 NOT_SPECIFIED（4）；数据块的头经 ID3D12Device5::CheckDriverMatchingIdentifier
 * 按 D3D12_SERIALIZED_DATA_APPLICATION_SPECIFIC_DRIVER_STATE 核对为
 * COMPATIBLE_WITH_DEVICE（0）
 * [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:213-220]。 */
static void
d12p_tools_asds(unsigned idx, ID3D12Device *dev)
{
   ID3D12DeviceTools1 *dtools1 = NULL;
   ID3D12Device5 *dev5 = NULL;
   ID3DBlob *blob = NULL;
   D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_STATUS status = D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_UNKNOWN;
   int match = -1;
   UINT64 bytes = 0ull;
   char head[2u * D12P_TOOLS_HEAD_BYTES + 1u];
   char why[160] = "";
   HRESULT qi_hr, state_hr = E_FAIL, dev5_hr = E_FAIL;
   int have_status = 0;

   d12p_tools_blob_len = 0;
   qi_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12DeviceTools1, (void **)&dtools1);
   if (SUCCEEDED(qi_hr) && dtools1 == NULL)
      qi_hr = E_NOINTERFACE;
   if (SUCCEEDED(qi_hr) && dtools1 != NULL) {
      state_hr = dtools1->lpVtbl->GetApplicationSpecificDriverState(dtools1, &blob);
      if (SUCCEEDED(state_hr) && blob != NULL) {
         const unsigned char *p = (const unsigned char *)blob->lpVtbl->GetBufferPointer(blob);
         const SIZE_T sz = blob->lpVtbl->GetBufferSize(blob);

         bytes = (UINT64)sz;
         d12p_tools_hex(p, sz < D12P_TOOLS_HEAD_BYTES ? (size_t)sz : (size_t)D12P_TOOLS_HEAD_BYTES, head,
                       sizeof(head));
         if (p != NULL && sz >= sizeof(D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER)) {
            D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER ident;

            memcpy(&ident, p, sizeof(ident));
            dev5_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
            if (SUCCEEDED(dev5_hr) && dev5 != NULL)
               match = (int)dev5->lpVtbl->CheckDriverMatchingIdentifier(
                  dev5, D3D12_SERIALIZED_DATA_APPLICATION_SPECIFIC_DRIVER_STATE, &ident);
         }
         if (p != NULL && sz <= D12P_TOOLS_BLOB_MAX) {
            memcpy(d12p_tools_blob, p, (size_t)sz);
            d12p_tools_blob_len = (size_t)sz;
         }
      }
      status = dtools1->lpVtbl->GetApplicationSpecificDriverBlobStatus(dtools1);
      have_status = 1;
   }
   if (bytes == 0ull)
      d12p_tools_hex(NULL, 0u, head, sizeof(head));

   printf("%s a%u test=tools_asds device_tools1_hr=0x%08lx state_hr=0x%08lx blob_bytes=%llu head=%s "
          "blob_status=%d device5_hr=0x%08lx match=%d supported=%d\n",
          D12P_TOOLS_TAG, idx, (unsigned long)qi_hr, (unsigned long)state_hr, (unsigned long long)bytes, head,
          have_status ? (int)status : -1, (unsigned long)dev5_hr, match, d12p_tools_asds_supported);

   if (dev5 != NULL)
      dev5->lpVtbl->Release(dev5);
   if (blob != NULL)
      blob->lpVtbl->Release(blob);
   if (dtools1 != NULL)
      dtools1->lpVtbl->Release(dtools1);

   if (!d12p_tools_asds_supported) {
      d12p_test_skip("tools_asds", idx, "asds_not_supported");
      return;
   }
   if (FAILED(qi_hr))
      snprintf(why, sizeof(why), "device_tools1_hr=0x%08lx", (unsigned long)qi_hr);
   else if (FAILED(state_hr))
      snprintf(why, sizeof(why), "state_hr=0x%08lx", (unsigned long)state_hr);
   else if (bytes < (UINT64)sizeof(D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER))
      snprintf(why, sizeof(why), "blob_bytes=%llu want>=%u", (unsigned long long)bytes,
               (unsigned)sizeof(D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER));
   else if (status != D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_NOT_SPECIFIED)
      snprintf(why, sizeof(why), "blob_status=%d want=%d", (int)status,
               (int)D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_NOT_SPECIFIED);
   else if (match != (int)D3D12_DRIVER_MATCHING_IDENTIFIER_COMPATIBLE_WITH_DEVICE)
      snprintf(why, sizeof(why), "match=%d want=%d device5_hr=0x%08lx", match,
               (int)D3D12_DRIVER_MATCHING_IDENTIFIER_COMPATIBLE_WITH_DEVICE, (unsigned long)dev5_hr);
   d12p_test("tools_asds", why[0] == '\0', why);
}

/* ---- 在新进程里交回应用特定驱动状态 ------------------------------------------ */

/* 子进程的关键行标签与三种交法。规范要求 SetApplicationSpecificDriverState 在进程里建任何
 * 设备之前调用（见 Application_Specific_Driver_State_v0_07.md 的调用次序一节），本进程已建过设备，因此交回在子进程里做：子进程按 LUID 找同一
 * 适配器，交回数据块（none 一种不交），再建 11_0 设备，读状态。三种的期望来自同一文件的测试计划一节：
 *   same   交回 tools_asds 取到的数据块           → USED（2）；另核新设备上取到的数据块与交回的相同；
 *   other  交回第 0 字节取反的数据块（GUID 不同） → IGNORED（3）；
 *   none   不交                                   → NOT_SPECIFIED（4）。 */
#define D12P_TOOLS_CHILD_TAG "D12P-TOOLSCHILD"

static const char *d12p_tools_child_mode;      /* -toolschild 的交法；为空时不是子进程 */
static uint32_t d12p_tools_child_luid_hi;
static uint32_t d12p_tools_child_luid_lo;
static const char *d12p_tools_child_hex;       /* 数据块的十六进制；none 时为空 */

/* 交给 SetApplicationSpecificDriverState 的数据块对象：只读的 ID3DBlob，内容在调用方的
 * 缓冲里，生存期覆盖整个子进程。引用计数只记数，不释放（对象在栈外的静态存储里）。 */
typedef struct D12P_TOOLS_BLOBOBJ {
   ID3DBlob iface;
   const void *data;
   SIZE_T size;
   LONG refs;
} D12P_TOOLS_BLOBOBJ;

/* {8BA5FB08-5195-40E2-AC58-0D989C3A0102}：ID3D10Blob（ID3DBlob）的接口号，取自 SDK 的
 * d3dcommon.h；本地定义，免得链接 dxguid。 */
static const GUID d12p_tools_iid_blob = { 0x8ba5fb08, 0x5195, 0x40e2, { 0xac, 0x58, 0x0d, 0x98, 0x9c, 0x3a, 0x01, 0x02 } };

static HRESULT STDMETHODCALLTYPE
d12p_tools_blob_qi(ID3DBlob *self, REFIID riid, void **out)
{
   if (out == NULL)
      return E_POINTER;
   if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &d12p_tools_iid_blob)) {
      *out = self;
      self->lpVtbl->AddRef(self);
      return S_OK;
   }
   *out = NULL;
   return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE
d12p_tools_blob_addref(ID3DBlob *self)
{
   return (ULONG)InterlockedIncrement(&((D12P_TOOLS_BLOBOBJ *)self)->refs);
}

static ULONG STDMETHODCALLTYPE
d12p_tools_blob_release(ID3DBlob *self)
{
   return (ULONG)InterlockedDecrement(&((D12P_TOOLS_BLOBOBJ *)self)->refs);
}

static LPVOID STDMETHODCALLTYPE
d12p_tools_blob_pointer(ID3DBlob *self)
{
   return (LPVOID)((D12P_TOOLS_BLOBOBJ *)self)->data;
}

static SIZE_T STDMETHODCALLTYPE
d12p_tools_blob_size(ID3DBlob *self)
{
   return ((D12P_TOOLS_BLOBOBJ *)self)->size;
}

static ID3D10BlobVtbl d12p_tools_blob_vtbl = {
   d12p_tools_blob_qi, d12p_tools_blob_addref, d12p_tools_blob_release, d12p_tools_blob_pointer,
   d12p_tools_blob_size,
};

/* 取建设备用的工厂（定义在下面"按 GPU 地址重建"一节） */
static HRESULT d12p_tools_device_factory(ID3D12DeviceFactory **out);

/* 十六进制串换成字节：只收偶数个十六进制字符，最多 cap 字节。回字节数，格式不对时回 -1。 */
static int
d12p_tools_unhex(const char *s, unsigned char *out, size_t cap)
{
   size_t n = strlen(s);

   if (n % 2u != 0u || n / 2u > cap)
      return -1;
   for (size_t i = 0; i < n / 2u; i++) {
      unsigned v;

      if (!isxdigit((unsigned char)s[2u * i]) || !isxdigit((unsigned char)s[2u * i + 1u]) ||
          sscanf(s + 2u * i, "%2x", &v) != 1)
         return -1;
      out[i] = (unsigned char)v;
   }
   return (int)(n / 2u);
}

/* -toolschild（内部参数，由 tools_asds_set 起）：交回数据块后建设备，打一行关键行
 * D12P-TOOLSCHILD mode=<交法> tools_hr=… set_hr=… device_hr=… status=… state_hr=… readback=…
 * 并退出：建出设备时退出码 0（是否符合期望由父进程判），其余 1。给了 -agility 时经同一个
 * 运行时的设备工厂取工具接口与建设备，没有给时取进程的运行时（d3d12probe-agility.exe 经
 * 导出的 D3D12SDKVersion 已落到包里的运行时上）。 */
static int
d12p_tools_child_run(void)
{
   static unsigned char data[D12P_TOOLS_BLOB_MAX];
   static D12P_TOOLS_BLOBOBJ obj;
   const int set = strcmp(d12p_tools_child_mode, "none") != 0;
   IDXGIFactory1 *dxgi = NULL;
   IDXGIAdapter1 *ad = NULL;
   ID3D12DeviceFactory *factory = NULL;
   ID3D12Tools2 *tools = NULL;
   ID3D12Device *dev = NULL;
   ID3D12DeviceTools1 *dtools1 = NULL;
   ID3DBlob *back = NULL;
   D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_STATUS status = D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_UNKNOWN;
   HRESULT tools_hr = S_OK, set_hr = S_OK, dev_hr = E_FAIL, state_hr = E_FAIL, dt_hr = E_FAIL;
   int n = 0, readback = 0, have_status = 0;

   setvbuf(stdout, NULL, _IONBF, 0);
   if (set) {
      n = d12p_tools_child_hex != NULL ? d12p_tools_unhex(d12p_tools_child_hex, data, sizeof(data)) : -1;
      if (n <= 0) {
         printf("%s mode=%s bad_blob=%s\n", D12P_TOOLS_CHILD_TAG, d12p_tools_child_mode,
                d12p_tools_child_hex != NULL ? d12p_tools_child_hex : "(none)");
         return 1;
      }
   }

   /* 按 LUID 找父进程的适配器 */
   if (SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&dxgi)) && dxgi != NULL) {
      for (unsigned i = 0;; i++) {
         IDXGIAdapter1 *a = NULL;
         DXGI_ADAPTER_DESC1 d;

         if (dxgi->lpVtbl->EnumAdapters1(dxgi, i, &a) != S_OK || a == NULL)
            break;
         memset(&d, 0, sizeof(d));
         a->lpVtbl->GetDesc1(a, &d);
         if ((uint32_t)d.AdapterLuid.HighPart == d12p_tools_child_luid_hi &&
             (uint32_t)d.AdapterLuid.LowPart == d12p_tools_child_luid_lo) {
            ad = a;
            break;
         }
         a->lpVtbl->Release(a);
      }
   }
   if (ad == NULL) {
      printf("%s mode=%s adapter=not_found luid=0x%x:0x%x\n", D12P_TOOLS_CHILD_TAG, d12p_tools_child_mode,
             d12p_tools_child_luid_hi, d12p_tools_child_luid_lo);
      if (dxgi != NULL)
         dxgi->lpVtbl->Release(dxgi);
      return 1;
   }

   /* 取工具接口并交回数据块：必须在本进程建任何设备之前 */
   if (g_agility_path != NULL) {
      tools_hr = d12p_tools_device_factory(&factory);
      if (SUCCEEDED(tools_hr))
         tools_hr = factory->lpVtbl->GetConfigurationInterface(factory, &CLSID_D3D12Tools, &IID_ID3D12Tools2,
                                                               (void **)&tools);
   } else {
      tools_hr = D3D12GetInterface(&CLSID_D3D12Tools, &IID_ID3D12Tools2, (void **)&tools);
   }
   if (SUCCEEDED(tools_hr) && tools == NULL)
      tools_hr = E_NOINTERFACE;
   if (set && SUCCEEDED(tools_hr)) {
      obj.iface.lpVtbl = &d12p_tools_blob_vtbl;
      obj.data = data;
      obj.size = (SIZE_T)n;
      obj.refs = 1;
      set_hr = tools->lpVtbl->SetApplicationSpecificDriverState(tools, (IUnknown *)ad, &obj.iface);
   }

   if (factory != NULL)
      dev_hr = factory->lpVtbl->CreateDevice(factory, (IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device,
                                             (void **)&dev);
   else
      dev_hr = d12p_create_device((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
   if (SUCCEEDED(dev_hr) && dev == NULL)
      dev_hr = E_FAIL;
   if (SUCCEEDED(dev_hr)) {
      dt_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12DeviceTools1, (void **)&dtools1);
      if (SUCCEEDED(dt_hr) && dtools1 != NULL) {
         status = dtools1->lpVtbl->GetApplicationSpecificDriverBlobStatus(dtools1);
         have_status = 1;
         state_hr = dtools1->lpVtbl->GetApplicationSpecificDriverState(dtools1, &back);
         if (SUCCEEDED(state_hr) && back != NULL && set)
            readback = back->lpVtbl->GetBufferSize(back) == (SIZE_T)n &&
                       memcmp(back->lpVtbl->GetBufferPointer(back), data, (size_t)n) == 0;
      }
   }

   printf("%s mode=%s tools_hr=0x%08lx set_hr=0x%08lx device_hr=0x%08lx device_tools1_hr=0x%08lx status=%d "
          "state_hr=0x%08lx readback=%d\n",
          D12P_TOOLS_CHILD_TAG, d12p_tools_child_mode, (unsigned long)tools_hr, (unsigned long)set_hr,
          (unsigned long)dev_hr, (unsigned long)dt_hr, have_status ? (int)status : -1, (unsigned long)state_hr,
          readback);

   if (back != NULL)
      back->lpVtbl->Release(back);
   if (dtools1 != NULL)
      dtools1->lpVtbl->Release(dtools1);
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
   if (tools != NULL)
      tools->lpVtbl->Release(tools);
   if (factory != NULL)
      factory->lpVtbl->Release(factory);
   ad->lpVtbl->Release(ad);
   dxgi->lpVtbl->Release(dxgi);
   return SUCCEEDED(dev_hr) ? 0 : 1;
}

/* 起一个子进程交回数据块并读它的关键行。回 0 = 读到关键行，*out 填好；回 -1 = 子进程没起来
 * 或没有关键行，why 写原因。 */
typedef struct D12P_TOOLS_CHILD_RESULT {
   unsigned long tools_hr, set_hr, device_hr;
   int status, readback;
} D12P_TOOLS_CHILD_RESULT;

static int
d12p_tools_child(unsigned idx, const char *mode, const LUID *luid, const unsigned char *blob, size_t n,
                 D12P_TOOLS_CHILD_RESULT *out, char *why, size_t whysz)
{
   char hex[2u * D12P_TOOLS_BLOB_MAX + 1u];
   char args[320];
   D12P_CHILD c;
   DWORD gle = 0, code = 0;
   int timed_out = 0, len;
   const char *key;

   memset(out, 0, sizeof(*out));
   out->status = -1;
   if (n > 0)
      d12p_tools_hex(blob, n, hex, sizeof(hex));
   else
      hex[0] = '\0';
   if (g_agility_path != NULL)
      len = snprintf(args, sizeof(args), "-agility \"%s\" -agilityver %u -toolschild %s 0x%x:0x%x %s",
                     g_agility_path, g_agility_ver, mode, (unsigned)luid->HighPart, (unsigned)luid->LowPart,
                     hex);
   else
      len = snprintf(args, sizeof(args), "-toolschild %s 0x%x:0x%x %s", mode, (unsigned)luid->HighPart,
                     (unsigned)luid->LowPart, hex);
   if (len < 0 || (size_t)len >= sizeof(args)) {
      snprintf(why, whysz, "mode=%s command_line_too_long bytes=%d", mode, len);
      return -1;
   }
   if (d12p_child_start(&c, args, NULL, 0u, &gle) != 0) {
      snprintf(why, whysz, "mode=%s child_start_failed gle=%lu", mode, (unsigned long)gle);
      return -1;
   }
   d12p_child_reap(&c, D12P_TOOLS_TAG, idx, mode, &code, &timed_out);
   key = d12p_child_reprint(d12p_child_output(&c), D12P_TOOLS_CHILD_TAG);
   if (key == NULL || timed_out ||
       sscanf(key, D12P_TOOLS_CHILD_TAG " mode=%*s tools_hr=0x%lx set_hr=0x%lx device_hr=0x%lx "
                   "device_tools1_hr=0x%*x status=%d state_hr=0x%*x readback=%d",
              &out->tools_hr, &out->set_hr, &out->device_hr, &out->status, &out->readback) != 5) {
      snprintf(why, whysz, "mode=%s no_key_line exit=0x%08lx timeout=%d", mode, (unsigned long)code, timed_out);
      d12p_child_free(&c);
      return -1;
   }
   d12p_child_free(&c);
   return 0;
}

/* tools_asds_set：三种交法各起一个子进程，状态与期望相同为 PASS。能力回答不支持时
 * SKIP reason=asds_not_supported；tools_asds 没有取到数据块时 SKIP reason=no_blob；取工具
 * 接口或交回失败（只在开发者模式下成功，规范第 86 行）时 SKIP reason=developer_mode，并写出
 * 对象、调用与 hr。 */
static void
d12p_tools_asds_set(unsigned idx, ID3D12Device *dev)
{
   static const struct {
      const char *mode;
      int want;
   } cases[] = {
      { "same", (int)D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_USED },
      { "other", (int)D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_IGNORED },
      { "none", (int)D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_NOT_SPECIFIED },
   };
   unsigned char other[D12P_TOOLS_BLOB_MAX];
   char why[192] = "";
   char reason[160];
   LUID luid;

   if (!d12p_tools_asds_supported) {
      d12p_test_skip("tools_asds_set", idx, "asds_not_supported");
      return;
   }
   if (d12p_tools_blob_len == 0) {
      d12p_test_skip("tools_asds_set", idx, "no_blob");
      return;
   }
   memset(&luid, 0, sizeof(luid));
   (void)dev->lpVtbl->GetAdapterLuid(dev, &luid);
   memcpy(other, d12p_tools_blob, d12p_tools_blob_len);
   other[0] = (unsigned char)~other[0];

   for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]) && why[0] == '\0'; i++) {
      D12P_TOOLS_CHILD_RESULT r;
      const int is_other = strcmp(cases[i].mode, "other") == 0;
      int want;

      if (d12p_tools_child(idx, cases[i].mode, &luid, is_other ? other : d12p_tools_blob,
                           strcmp(cases[i].mode, "none") == 0 ? 0u : d12p_tools_blob_len, &r, why,
                           sizeof(why)) != 0)
         break;
      printf("%s a%u test=tools_asds_set mode=%s tools_hr=0x%08lx set_hr=0x%08lx device_hr=0x%08lx status=%d "
             "want=%d readback=%d\n",
             D12P_TOOLS_TAG, idx, cases[i].mode, r.tools_hr, r.set_hr, r.device_hr, r.status, cases[i].want,
             r.readback);
      /* 取工具接口失败，或第一种交法（same）交回失败：开发者模式没有打开 */
      if (FAILED((HRESULT)r.tools_hr) || (FAILED((HRESULT)r.set_hr) && !is_other)) {
         snprintf(reason, sizeof(reason), "developer_mode object=ID3D12Tools2 call=%s hr=0x%08lx",
                  FAILED((HRESULT)r.tools_hr) ? "D3D12GetInterface" : "SetApplicationSpecificDriverState",
                  FAILED((HRESULT)r.tools_hr) ? r.tools_hr : r.set_hr);
         d12p_test_skip("tools_asds_set", idx, reason);
         return;
      }
      /* same 已交回成功而 other 被拒绝：运行时自己核对了数据块，没有交给驱动，驱动应回
       * NOT_SPECIFIED。这是运行时的行为，按"没有交来"判，不判驱动失败。 */
      want = cases[i].want;
      if (is_other && FAILED((HRESULT)r.set_hr)) {
         want = (int)D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_NOT_SPECIFIED;
         printf("%s a%u test=tools_asds_set mode=other runtime_rejected=1 set_hr=0x%08lx want=%d\n", D12P_TOOLS_TAG,
                idx, r.set_hr, want);
      }
      if (FAILED((HRESULT)r.device_hr))
         snprintf(why, sizeof(why), "mode=%s device_hr=0x%08lx", cases[i].mode, r.device_hr);
      else if (r.status != want)
         snprintf(why, sizeof(why), "mode=%s status=%d want=%d", cases[i].mode, r.status, want);
      else if (strcmp(cases[i].mode, "same") == 0 && !r.readback)
         snprintf(why, sizeof(why), "mode=same readback=0");
   }
   d12p_test("tools_asds_set", why[0] == '\0', why);
}

/* ---- 按 GPU 地址重建 -------------------------------------------------------- */

/* 取建设备用的工厂。给了 -agility 时照 d12p_agility_create 的做法经指定目录里的运行时取
 * 工厂，不让第二台设备落到系统运行时上；没有给时取系统的 ID3D12DeviceFactory。这两个调用
 * 与取工具接口一样要开发者模式。 */
static HRESULT
d12p_tools_device_factory(ID3D12DeviceFactory **out)
{
   ID3D12SDKConfiguration1 *config = NULL;
   HRESULT hr;

   *out = NULL;
   if (g_agility_path == NULL) {
      hr = D3D12GetInterface(&CLSID_D3D12DeviceFactory, &IID_ID3D12DeviceFactory, (void **)out);
      if (SUCCEEDED(hr) && *out == NULL)
         hr = E_NOINTERFACE;
      return hr;
   }
   hr = D3D12GetInterface(&CLSID_D3D12SDKConfiguration, &IID_ID3D12SDKConfiguration1, (void **)&config);
   if (SUCCEEDED(hr) && config == NULL)
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr))
      hr = config->lpVtbl->CreateDeviceFactory(config, g_agility_ver, g_agility_path, &IID_ID3D12DeviceFactory,
                                               (void **)out);
   if (SUCCEEDED(hr) && *out == NULL)
      hr = E_NOINTERFACE;
   if (config != NULL)
      config->lpVtbl->Release(config);
   return hr;
}

/* 一个默认堆，对齐交给运行时；Flags 决定这个堆能放哪一类资源（照 d12p_tex_heap 的写法，
 * 见 d3d12probe_tex.h） */
static HRESULT
d12p_tools_heap_create(ID3D12Device *dev, UINT64 bytes, D3D12_HEAP_FLAGS flags, ID3D12Heap **out)
{
   D3D12_HEAP_DESC hdesc;

   *out = NULL;
   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = bytes;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = flags;
   return dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)out);
}

/* 堆上偏移 0 的一个放置缓冲，从 COMMON 开始（与 d12p_buffer_create 在默认堆上的写法相同） */
static HRESULT
d12p_tools_placed_buffer(ID3D12Device *dev, ID3D12Heap *heap, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_RESOURCE_DESC desc;

   *out = NULL;
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);
   return dev->lpVtbl->CreatePlacedResource(dev, heap, 0ull, &desc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                           &IID_ID3D12Resource, (void **)out);
}

/* 资源或堆的分配范围：ID3D12PageableTools 可以从资源与堆上取
 * [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:141]。取接口与取范围合成一个
 * 返回值，取不到接口时是 E_NOINTERFACE 一类，调用方按 hr 写原因 */
static HRESULT
d12p_tools_allocation(IUnknown *obj, D3D12_GPU_VIRTUAL_ADDRESS_RANGE *out)
{
   ID3D12PageableTools *ptools = NULL;
   HRESULT hr;

   hr = obj->lpVtbl->QueryInterface(obj, &IID_ID3D12PageableTools, (void **)&ptools);
   if (SUCCEEDED(hr) && ptools == NULL)
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr))
      hr = ptools->lpVtbl->GetAllocation(ptools, out);
   if (ptools != NULL)
      ptools->lpVtbl->Release(ptools);
   return hr;
}

/* 回放端的第一段，照 tools_recreate 的同一段写：取建设备用的工厂、取 ID3D12Tools1、预留
 * 范围、由工厂建设备。成功时 *out 是新设备（调用方之后把它交给运行器）并返回 1。失败时打
 * stage=replay 行、把 SKIP 原因写进 reason 并返回 0。预留列表只管这一次建设备：建完就清掉，
 * 不清的话下一个适配器上的设备也会收到这一段范围。 */
static int
d12p_tools_replay_open(unsigned idx, const char *name, D3D12_GPU_VIRTUAL_ADDRESS_RANGE *alloc,
                       ID3D12Device **out, char *reason, size_t reasonsz)
{
   ID3D12DeviceFactory *factory = NULL;
   ID3D12Tools1 *tools = NULL;
   HRESULT fac_hr, cfg_hr = E_FAIL, rsv_hr = E_FAIL, dev_hr = E_FAIL;

   *out = NULL;
   fac_hr = d12p_tools_device_factory(&factory);
   if (SUCCEEDED(fac_hr) && factory != NULL) {
      cfg_hr = factory->lpVtbl->GetConfigurationInterface(factory, &CLSID_D3D12Tools, &IID_ID3D12Tools1,
                                                          (void **)&tools);
      if (SUCCEEDED(cfg_hr) && tools == NULL)
         cfg_hr = E_NOINTERFACE;
   }
   if (SUCCEEDED(cfg_hr) && tools != NULL) {
      rsv_hr = tools->lpVtbl->ReserveGPUVARangesAtCreate(tools, alloc, 1u);
      dev_hr = factory->lpVtbl->CreateDevice(factory, (IUnknown *)d12p_gfx_runner.ctx->dxgi,
                                             D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)out);
      if (SUCCEEDED(dev_hr) && *out == NULL)
         dev_hr = E_FAIL;
      tools->lpVtbl->ClearReservedGPUVARangesList(tools);
   }
   if (tools != NULL)
      tools->lpVtbl->Release(tools);
   if (factory != NULL)
      factory->lpVtbl->Release(factory);

   if (SUCCEEDED(fac_hr) && SUCCEEDED(cfg_hr) && SUCCEEDED(rsv_hr) && SUCCEEDED(dev_hr))
      return 1;
   if (*out != NULL) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
   }
   printf("%s a%u test=%s stage=replay factory_hr=0x%08lx config_hr=0x%08lx reserve_hr=0x%08lx "
          "device_hr=0x%08lx agility=%d\n",
          D12P_TOOLS_TAG, idx, name, (unsigned long)fac_hr, (unsigned long)cfg_hr, (unsigned long)rsv_hr,
          (unsigned long)dev_hr, g_agility_path != NULL);
   /* 预留失败的 hr 单独写出对象与调用名：读日志的人据此认出是哪一个调用拒绝的 */
   if (FAILED(rsv_hr))
      snprintf(reason, reasonsz, "developer_mode object=ID3D12Tools1 call=ReserveGPUVARangesAtCreate hr=0x%08lx",
               (unsigned long)rsv_hr);
   else
      snprintf(reason, reasonsz, "developer_mode hr=0x%08lx",
               (unsigned long)(FAILED(fac_hr) ? fac_hr : (FAILED(cfg_hr) ? cfg_hr : dev_hr)));
   return 0;
}

/* tools_recreate：运行时报 RecreateAtTier=1 时按第一台设备上一块 65536 字节提交缓冲的分配
 * 范围重建一台设备，在同一地址上建同样的缓冲。第一台设备必须先释放：D3D12 对同一适配器
 * 只保留一台设备对象，旧设备的引用没有放完时建设备拿到的是同一个对象，预留的范围也就不
 * 会进新设备。释放之后运行器手里的设备换成第二台，由运行器在本组结束时释放。 */
static void
d12p_tools_recreate(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS20 o20;
   ID3D12Resource *res = NULL, *res2 = NULL;
   ID3D12PageableTools *ptools = NULL;
   ID3D12DeviceFactory *factory = NULL;
   ID3D12Tools1 *tools = NULL;
   ID3D12DeviceTools *dtools = NULL;
   ID3D12Device *dev2 = NULL;
   D3D12_GPU_VIRTUAL_ADDRESS_RANGE alloc;
   UINT64 va1 = 0ull;
   HRESULT opt_hr, res_hr = E_FAIL, pt_hr = E_FAIL, alloc_hr = E_FAIL;
   HRESULT fac_hr, cfg_hr = E_FAIL, rsv_hr = E_FAIL, dev_hr = E_FAIL, dt_hr = E_FAIL;
   HRESULT removed = S_OK;
   char reason[96];
   char why[192] = "";
   int kept = 0;

   memset(&o20, 0, sizeof(o20));
   memset(&alloc, 0, sizeof(alloc));
   opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS20, &o20, (UINT)sizeof(o20));
   if (FAILED(opt_hr) || o20.RecreateAtTier != D3D12_RECREATE_AT_TIER_1) {
      printf("%s a%u test=tools_recreate opt20_hr=0x%08lx recreate_at_tier=%u\n", D12P_TOOLS_TAG, idx,
             (unsigned long)opt_hr, (unsigned)o20.RecreateAtTier);
      d12p_test_skip("tools_recreate", idx, "recreate_at_tier_0");
      return;
   }

   /* 第一台设备上记下分配范围：65536 字节的默认堆提交缓冲 */
   res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_TOOLS_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE, &res);
   if (SUCCEEDED(res_hr) && res != NULL) {
      pt_hr = res->lpVtbl->QueryInterface(res, &IID_ID3D12PageableTools, (void **)&ptools);
      if (SUCCEEDED(pt_hr) && ptools == NULL)
         pt_hr = E_NOINTERFACE;
   }
   if (SUCCEEDED(pt_hr) && ptools != NULL)
      alloc_hr = ptools->lpVtbl->GetAllocation(ptools, &alloc);
   if (ptools != NULL)
      ptools->lpVtbl->Release(ptools);
   if (res != NULL)
      res->lpVtbl->Release(res);

   if (FAILED(res_hr) || FAILED(pt_hr) || FAILED(alloc_hr)) {
      printf("%s a%u test=tools_recreate stage=record buffer_hr=0x%08lx pageable_tools_hr=0x%08lx "
             "alloc_hr=0x%08lx bytes=%llu\n",
             D12P_TOOLS_TAG, idx, (unsigned long)res_hr, (unsigned long)pt_hr, (unsigned long)alloc_hr,
             (unsigned long long)D12P_TOOLS_BUF_BYTES);
      if (FAILED(res_hr))
         snprintf(why, sizeof(why), "buffer_hr=0x%08lx bytes=%llu", (unsigned long)res_hr,
                  (unsigned long long)D12P_TOOLS_BUF_BYTES);
      else if (FAILED(pt_hr))
         snprintf(why, sizeof(why), "pageable_tools_hr=0x%08lx", (unsigned long)pt_hr);
      else
         snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)alloc_hr);
      d12p_test("tools_recreate", 0, why);
      return;
   }

   /* 释放第一台设备：预留的范围只在建设备时交给驱动 */
   kept = (int)dev->lpVtbl->Release(dev);
   if (d12p_gfx_runner.dev != NULL)
      *d12p_gfx_runner.dev = NULL;
   printf("%s a%u test=tools_recreate stage=release refs=%d want=0x%016llx alloc_size=%llu\n", D12P_TOOLS_TAG, idx,
          kept, (unsigned long long)alloc.StartAddress, (unsigned long long)alloc.SizeInBytes);

   /* 回放：取工厂与工具接口，预留范围，再由工厂建设备 */
   fac_hr = d12p_tools_device_factory(&factory);
   if (SUCCEEDED(fac_hr) && factory != NULL) {
      cfg_hr = factory->lpVtbl->GetConfigurationInterface(factory, &CLSID_D3D12Tools, &IID_ID3D12Tools1,
                                                          (void **)&tools);
      if (SUCCEEDED(cfg_hr) && tools == NULL)
         cfg_hr = E_NOINTERFACE;
   }
   if (SUCCEEDED(cfg_hr) && tools != NULL) {
      rsv_hr = tools->lpVtbl->ReserveGPUVARangesAtCreate(tools, &alloc, 1u);
      dev_hr = factory->lpVtbl->CreateDevice(factory, (IUnknown *)d12p_gfx_runner.ctx->dxgi,
                                             D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev2);
      if (SUCCEEDED(dev_hr) && dev2 == NULL)
         dev_hr = E_FAIL;
      /* 预留列表只管这一次建设备：不清掉的话，下一个适配器上的设备也会收到这一段范围 */
      tools->lpVtbl->ClearReservedGPUVARangesList(tools);
   }

   if (FAILED(fac_hr) || FAILED(cfg_hr) || FAILED(rsv_hr) || FAILED(dev_hr)) {
      const HRESULT first = FAILED(fac_hr) ? fac_hr : (FAILED(cfg_hr) ? cfg_hr : (FAILED(rsv_hr) ? rsv_hr : dev_hr));

      printf("%s a%u test=tools_recreate stage=replay factory_hr=0x%08lx config_hr=0x%08lx "
             "reserve_hr=0x%08lx device_hr=0x%08lx agility=%d\n",
             D12P_TOOLS_TAG, idx, (unsigned long)fac_hr, (unsigned long)cfg_hr, (unsigned long)rsv_hr,
             (unsigned long)dev_hr, g_agility_path != NULL);
      if (dev2 != NULL)
         dev2->lpVtbl->Release(dev2);
      if (tools != NULL)
         tools->lpVtbl->Release(tools);
      if (factory != NULL)
         factory->lpVtbl->Release(factory);
      /* 预留失败的 hr 单独写出对象与调用名：读日志的人据此认出是哪一个调用拒绝的 */
      if (FAILED(rsv_hr))
         snprintf(reason, sizeof(reason),
                  "developer_mode object=ID3D12Tools1 call=ReserveGPUVARangesAtCreate hr=0x%08lx",
                  (unsigned long)rsv_hr);
      else
         snprintf(reason, sizeof(reason), "developer_mode hr=0x%08lx", (unsigned long)first);
      d12p_test_skip("tools_recreate", idx, reason);
      return;
   }
   if (tools != NULL)
      tools->lpVtbl->Release(tools);
   if (factory != NULL)
      factory->lpVtbl->Release(factory);

   /* 第二台设备交给运行器：本子测试之后不释放它，运行器在下一个子测试开始时从同一处取回，
    * 在组末释放 */
   if (d12p_gfx_runner.dev != NULL)
      *d12p_gfx_runner.dev = dev2;
   d12p_devcaps(dev2, &d12p_gfx_runner.ctx->caps);
   d12p_caps_line(idx, &d12p_gfx_runner.ctx->caps);

   /* 在同一地址上建同样的缓冲 */
   dt_hr = dev2->lpVtbl->QueryInterface(dev2, &IID_ID3D12DeviceTools, (void **)&dtools);
   if (SUCCEEDED(dt_hr) && dtools == NULL)
      dt_hr = E_NOINTERFACE;
   if (SUCCEEDED(dt_hr) && dtools != NULL)
      dtools->lpVtbl->SetNextAllocationAddress(dtools, alloc.StartAddress);
   res_hr = d12p_buffer_create(dev2, D3D12_HEAP_TYPE_DEFAULT, D12P_TOOLS_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE,
                               &res2);
   if (SUCCEEDED(res_hr) && res2 != NULL)
      va1 = res2->lpVtbl->GetGPUVirtualAddress(res2);
   removed = dev2->lpVtbl->GetDeviceRemovedReason(dev2);

   printf("%s a%u test=tools_recreate stage=replay2 device_tools_hr=0x%08lx buffer_hr=0x%08lx "
          "want=0x%016llx got=0x%016llx same=%d removed=0x%08lx\n",
          D12P_TOOLS_TAG, idx, (unsigned long)dt_hr, (unsigned long)res_hr, (unsigned long long)alloc.StartAddress,
          (unsigned long long)va1, va1 == alloc.StartAddress, (unsigned long)removed);

   if (FAILED(dt_hr))
      snprintf(why, sizeof(why), "device_tools_hr=0x%08lx want=0x%016llx", (unsigned long)dt_hr,
               (unsigned long long)alloc.StartAddress);
   else if (FAILED(res_hr))
      snprintf(why, sizeof(why), "buffer_hr=0x%08lx bytes=%llu want=0x%016llx", (unsigned long)res_hr,
               (unsigned long long)D12P_TOOLS_BUF_BYTES, (unsigned long long)alloc.StartAddress);
   else if (va1 != alloc.StartAddress)
      snprintf(why, sizeof(why), "address want=0x%016llx got=0x%016llx", (unsigned long long)alloc.StartAddress,
               (unsigned long long)va1);
   else if (removed != S_OK)
      snprintf(why, sizeof(why), "device removed reason=0x%08lx want=0x%016llx", (unsigned long)removed,
               (unsigned long long)alloc.StartAddress);

   if (res2 != NULL)
      res2->lpVtbl->Release(res2);
   if (dtools != NULL)
      dtools->lpVtbl->Release(dtools);
   d12p_test("tools_recreate", why[0] == '\0', why);
}

/* tools_recreate_heap：按第一台设备上一个 64 KiB 的只放缓冲的堆、以及堆上偏移 0 的放置
 * 缓冲，重建一台设备。记录端经堆的 ID3D12PageableTools::GetAllocation 取堆的分配范围
 * （应用建 ID3D12Heap 时运行时把堆描述与同宽的缓冲描述一起交下，地址经缓冲描述交下，见
 * docs/d3d12/memory/heaps/design.md）；回放端先释放第一台设备，预留这个范围再建第二台，
 * SetNextAllocationAddress 之后建同样的堆与放置缓冲。判定看第一个不满足的条件：设备上取
 * 不到 ID3D12DeviceTools、建堆失败、堆的分配范围取不到、放置缓冲建不成、新堆的起点与记录
 * 端不同、放置缓冲的 GPU 地址不等于该起点、设备被移除。 */
static void
d12p_tools_recreate_heap(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS20 o20;
   ID3D12Heap *heap = NULL, *heap2 = NULL;
   ID3D12Resource *res = NULL, *res2 = NULL;
   ID3D12Device *dev2 = NULL;
   ID3D12DeviceTools *dtools = NULL;
   D3D12_GPU_VIRTUAL_ADDRESS_RANGE alloc, alloc2;
   UINT64 va = 0ull;
   HRESULT opt_hr, heap_hr = E_FAIL, alloc_hr = E_FAIL, placed_hr = E_FAIL;
   HRESULT dt_hr = E_FAIL, heap2_hr = E_FAIL, alloc2_hr = E_FAIL, placed2_hr = E_FAIL;
   HRESULT removed = S_OK;
   char reason[128];
   char why[192] = "";
   int kept = 0, same = 0;

   memset(&o20, 0, sizeof(o20));
   memset(&alloc, 0, sizeof(alloc));
   memset(&alloc2, 0, sizeof(alloc2));
   opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS20, &o20, (UINT)sizeof(o20));
   if (FAILED(opt_hr) || o20.RecreateAtTier != D3D12_RECREATE_AT_TIER_1) {
      printf("%s a%u test=tools_recreate_heap opt20_hr=0x%08lx recreate_at_tier=%u\n", D12P_TOOLS_TAG, idx,
             (unsigned long)opt_hr, (unsigned)o20.RecreateAtTier);
      d12p_test_skip("tools_recreate_heap", idx, "recreate_at_tier_0");
      return;
   }

   /* 第一台设备上记下堆的分配范围：64 KiB 的默认堆，偏移 0 上一个同宽的放置缓冲 */
   heap_hr = d12p_tools_heap_create(dev, D12P_TOOLS_BUF_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, &heap);
   if (SUCCEEDED(heap_hr) && heap == NULL)
      heap_hr = E_FAIL;
   if (SUCCEEDED(heap_hr))
      alloc_hr = d12p_tools_allocation((IUnknown *)heap, &alloc);
   if (SUCCEEDED(alloc_hr))
      placed_hr = d12p_tools_placed_buffer(dev, heap, D12P_TOOLS_BUF_BYTES, &res);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);

   if (FAILED(heap_hr) || FAILED(alloc_hr) || FAILED(placed_hr)) {
      printf("%s a%u test=tools_recreate_heap stage=record heap_hr=0x%08lx alloc_hr=0x%08lx "
             "placed_hr=0x%08lx bytes=%llu flags=allow_only_buffers\n",
             D12P_TOOLS_TAG, idx, (unsigned long)heap_hr, (unsigned long)alloc_hr, (unsigned long)placed_hr,
             (unsigned long long)D12P_TOOLS_BUF_BYTES);
      if (FAILED(heap_hr))
         snprintf(why, sizeof(why), "heap_hr=0x%08lx bytes=%llu", (unsigned long)heap_hr,
                  (unsigned long long)D12P_TOOLS_BUF_BYTES);
      else if (FAILED(alloc_hr))
         snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)alloc_hr);
      else
         snprintf(why, sizeof(why), "placed_hr=0x%08lx bytes=%llu", (unsigned long)placed_hr,
                  (unsigned long long)D12P_TOOLS_BUF_BYTES);
      d12p_test("tools_recreate_heap", 0, why);
      return;
   }

   /* 释放第一台设备：预留的范围只在建设备时交给驱动 */
   kept = (int)dev->lpVtbl->Release(dev);
   if (d12p_gfx_runner.dev != NULL)
      *d12p_gfx_runner.dev = NULL;
   printf("%s a%u test=tools_recreate_heap stage=release refs=%d want=0x%016llx alloc_size=%llu\n", D12P_TOOLS_TAG,
          idx, kept, (unsigned long long)alloc.StartAddress, (unsigned long long)alloc.SizeInBytes);

   /* 回放：预留这个范围，建第二台设备 */
   if (!d12p_tools_replay_open(idx, "tools_recreate_heap", &alloc, &dev2, reason, sizeof(reason))) {
      d12p_test_skip("tools_recreate_heap", idx, reason);
      return;
   }
   if (d12p_gfx_runner.dev != NULL)
      *d12p_gfx_runner.dev = dev2;
   d12p_devcaps(dev2, &d12p_gfx_runner.ctx->caps);
   d12p_caps_line(idx, &d12p_gfx_runner.ctx->caps);

   /* 在这个地址上建同样的堆，再在偏移 0 上建放置缓冲 */
   dt_hr = dev2->lpVtbl->QueryInterface(dev2, &IID_ID3D12DeviceTools, (void **)&dtools);
   if (SUCCEEDED(dt_hr) && dtools == NULL)
      dt_hr = E_NOINTERFACE;
   if (SUCCEEDED(dt_hr))
      dtools->lpVtbl->SetNextAllocationAddress(dtools, alloc.StartAddress);
   heap2_hr = d12p_tools_heap_create(dev2, D12P_TOOLS_BUF_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, &heap2);
   if (SUCCEEDED(heap2_hr) && heap2 == NULL)
      heap2_hr = E_FAIL;
   if (SUCCEEDED(heap2_hr))
      alloc2_hr = d12p_tools_allocation((IUnknown *)heap2, &alloc2);
   if (SUCCEEDED(alloc2_hr))
      placed2_hr = d12p_tools_placed_buffer(dev2, heap2, D12P_TOOLS_BUF_BYTES, &res2);
   if (SUCCEEDED(placed2_hr) && res2 != NULL)
      va = res2->lpVtbl->GetGPUVirtualAddress(res2);
   removed = dev2->lpVtbl->GetDeviceRemovedReason(dev2);
   same = alloc2.StartAddress == alloc.StartAddress && va == alloc.StartAddress;

   printf("%s a%u test=tools_recreate_heap stage=replay2 device_tools_hr=0x%08lx heap_hr=0x%08lx "
          "alloc_hr=0x%08lx placed_hr=0x%08lx want=0x%016llx got_heap=0x%016llx got_buffer=0x%016llx "
          "same=%d removed=0x%08lx\n",
          D12P_TOOLS_TAG, idx, (unsigned long)dt_hr, (unsigned long)heap2_hr, (unsigned long)alloc2_hr,
          (unsigned long)placed2_hr, (unsigned long long)alloc.StartAddress,
          (unsigned long long)alloc2.StartAddress, (unsigned long long)va, same, (unsigned long)removed);

   if (FAILED(dt_hr))
      snprintf(why, sizeof(why), "device_tools_hr=0x%08lx want=0x%016llx", (unsigned long)dt_hr,
               (unsigned long long)alloc.StartAddress);
   else if (FAILED(heap2_hr))
      snprintf(why, sizeof(why), "heap_hr=0x%08lx bytes=%llu want=0x%016llx", (unsigned long)heap2_hr,
               (unsigned long long)D12P_TOOLS_BUF_BYTES, (unsigned long long)alloc.StartAddress);
   else if (FAILED(alloc2_hr))
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)alloc2_hr);
   else if (FAILED(placed2_hr))
      snprintf(why, sizeof(why), "placed_hr=0x%08lx bytes=%llu want=0x%016llx", (unsigned long)placed2_hr,
               (unsigned long long)D12P_TOOLS_BUF_BYTES, (unsigned long long)alloc.StartAddress);
   else if (alloc2.StartAddress != alloc.StartAddress)
      snprintf(why, sizeof(why), "heap address want=0x%016llx got=0x%016llx",
               (unsigned long long)alloc.StartAddress, (unsigned long long)alloc2.StartAddress);
   else if (va != alloc.StartAddress)
      snprintf(why, sizeof(why), "buffer address want=0x%016llx got=0x%016llx",
               (unsigned long long)alloc.StartAddress, (unsigned long long)va);
   else if (removed != S_OK)
      snprintf(why, sizeof(why), "device removed reason=0x%08lx want=0x%016llx", (unsigned long)removed,
               (unsigned long long)alloc.StartAddress);

   if (res2 != NULL)
      res2->lpVtbl->Release(res2);
   if (heap2 != NULL)
      heap2->lpVtbl->Release(heap2);
   if (dtools != NULL)
      dtools->lpVtbl->Release(dtools);
   d12p_test("tools_recreate_heap", why[0] == '\0', why);
}

/* tools_recreate_texheap：与 tools_recreate_heap 同样的记录与回放，堆改为只放非渲染目标、
 * 非深度模板的纹理，堆上不放资源。这项子测试只记录，供在开发板上读出"只放纹理的堆在
 * SetNextAllocationAddress 之后运行时是否按给定地址建它"：两端的 hr、分配范围起点与
 * same 都写进行里；堆的两端都建出且分配范围都取到即 PASS，same 与 removed 只记录、不判。
 * 两端的行于是总是打出来的，与 tools_recreate 在记录成功时不打 record 行不同。 */
static void
d12p_tools_recreate_texheap(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS20 o20;
   ID3D12Heap *heap = NULL, *heap2 = NULL;
   ID3D12Device *dev2 = NULL;
   ID3D12DeviceTools *dtools = NULL;
   D3D12_GPU_VIRTUAL_ADDRESS_RANGE alloc, alloc2;
   HRESULT opt_hr, heap_hr = E_FAIL, alloc_hr = E_FAIL, dt_hr = E_FAIL;
   HRESULT heap2_hr = E_FAIL, alloc2_hr = E_FAIL;
   HRESULT removed = S_OK;
   char reason[128];
   char why[192] = "";
   int kept = 0, same = 0;

   memset(&o20, 0, sizeof(o20));
   memset(&alloc, 0, sizeof(alloc));
   memset(&alloc2, 0, sizeof(alloc2));
   opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS20, &o20, (UINT)sizeof(o20));
   if (FAILED(opt_hr) || o20.RecreateAtTier != D3D12_RECREATE_AT_TIER_1) {
      printf("%s a%u test=tools_recreate_texheap opt20_hr=0x%08lx recreate_at_tier=%u\n", D12P_TOOLS_TAG, idx,
             (unsigned long)opt_hr, (unsigned)o20.RecreateAtTier);
      d12p_test_skip("tools_recreate_texheap", idx, "recreate_at_tier_0");
      return;
   }

   /* 第一台设备上记下只放纹理的堆的分配范围 */
   heap_hr = d12p_tools_heap_create(dev, D12P_TOOLS_BUF_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
                                   &heap);
   if (SUCCEEDED(heap_hr) && heap == NULL)
      heap_hr = E_FAIL;
   if (SUCCEEDED(heap_hr))
      alloc_hr = d12p_tools_allocation((IUnknown *)heap, &alloc);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   printf("%s a%u test=tools_recreate_texheap stage=record heap_hr=0x%08lx alloc_hr=0x%08lx "
          "want=0x%016llx alloc_size=%llu bytes=%llu flags=allow_only_non_rt_ds_textures\n",
          D12P_TOOLS_TAG, idx, (unsigned long)heap_hr, (unsigned long)alloc_hr,
          (unsigned long long)alloc.StartAddress, (unsigned long long)alloc.SizeInBytes,
          (unsigned long long)D12P_TOOLS_BUF_BYTES);

   if (FAILED(heap_hr) || FAILED(alloc_hr)) {
      if (FAILED(heap_hr))
         snprintf(why, sizeof(why), "heap_hr=0x%08lx bytes=%llu", (unsigned long)heap_hr,
                  (unsigned long long)D12P_TOOLS_BUF_BYTES);
      else
         snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)alloc_hr);
      d12p_test("tools_recreate_texheap", 0, why);
      return;
   }

   /* 释放第一台设备：预留的范围只在建设备时交给驱动 */
   kept = (int)dev->lpVtbl->Release(dev);
   if (d12p_gfx_runner.dev != NULL)
      *d12p_gfx_runner.dev = NULL;
   printf("%s a%u test=tools_recreate_texheap stage=release refs=%d want=0x%016llx alloc_size=%llu\n",
          D12P_TOOLS_TAG, idx, kept, (unsigned long long)alloc.StartAddress,
          (unsigned long long)alloc.SizeInBytes);

   /* 回放：预留这个范围，建第二台设备，再在给定地址上建同样的堆 */
   if (!d12p_tools_replay_open(idx, "tools_recreate_texheap", &alloc, &dev2, reason, sizeof(reason))) {
      d12p_test_skip("tools_recreate_texheap", idx, reason);
      return;
   }
   if (d12p_gfx_runner.dev != NULL)
      *d12p_gfx_runner.dev = dev2;
   d12p_devcaps(dev2, &d12p_gfx_runner.ctx->caps);
   d12p_caps_line(idx, &d12p_gfx_runner.ctx->caps);

   dt_hr = dev2->lpVtbl->QueryInterface(dev2, &IID_ID3D12DeviceTools, (void **)&dtools);
   if (SUCCEEDED(dt_hr) && dtools == NULL)
      dt_hr = E_NOINTERFACE;
   if (SUCCEEDED(dt_hr))
      dtools->lpVtbl->SetNextAllocationAddress(dtools, alloc.StartAddress);
   heap2_hr = d12p_tools_heap_create(dev2, D12P_TOOLS_BUF_BYTES,
                                     D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap2);
   if (SUCCEEDED(heap2_hr) && heap2 == NULL)
      heap2_hr = E_FAIL;
   if (SUCCEEDED(heap2_hr))
      alloc2_hr = d12p_tools_allocation((IUnknown *)heap2, &alloc2);
   removed = dev2->lpVtbl->GetDeviceRemovedReason(dev2);
   same = alloc2.StartAddress == alloc.StartAddress;

   printf("%s a%u test=tools_recreate_texheap stage=replay2 device_tools_hr=0x%08lx heap_hr=0x%08lx "
          "alloc_hr=0x%08lx want=0x%016llx got_heap=0x%016llx same=%d removed=0x%08lx\n",
          D12P_TOOLS_TAG, idx, (unsigned long)dt_hr, (unsigned long)heap2_hr, (unsigned long)alloc2_hr,
          (unsigned long long)alloc.StartAddress, (unsigned long long)alloc2.StartAddress, same,
          (unsigned long)removed);

   if (FAILED(heap2_hr))
      snprintf(why, sizeof(why), "heap_hr=0x%08lx bytes=%llu want=0x%016llx", (unsigned long)heap2_hr,
               (unsigned long long)D12P_TOOLS_BUF_BYTES, (unsigned long long)alloc.StartAddress);
   else if (FAILED(alloc2_hr))
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)alloc2_hr);

   if (heap2 != NULL)
      heap2->lpVtbl->Release(heap2);
   if (dtools != NULL)
      dtools->lpVtbl->Release(dtools);
   d12p_test("tools_recreate_texheap", why[0] == '\0', why);
}

static const D12P_SUBTEST d12p_tools_tests[] = {
   { "tools_caps", d12p_tools_caps, NULL },
   { "tools_ifaces", d12p_tools_ifaces, NULL },
   { "tools_asds", d12p_tools_asds, NULL },
   { "tools_asds_set", d12p_tools_asds_set, NULL },
   { "tools_recreate", d12p_tools_recreate, NULL },
   { "tools_recreate_heap", d12p_tools_recreate_heap, NULL },
   { "tools_recreate_texheap", d12p_tools_recreate_texheap, NULL },
};

static const D12P_GROUP d12p_tools_group = {
   d12p_tools_tests, (unsigned)(sizeof(d12p_tools_tests) / sizeof(d12p_tools_tests[0])), NULL,
};

/* 运行 -tools 组：经图形组的 11_0 运行器建设备与运行七个子测试 */
static int
d12p_tools_run(PfnD3D12CreateDevice create12)
{
   return d12p_gfx_run_group(create12, &d12p_tools_group);
}

#endif

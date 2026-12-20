/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_pso.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -pso 组（文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具之后包含一次，不单独编译。用那里的判定（d12p_test）、
 * 进程私有字节数（d12p_proc_usage）、每台设备查一次的能力（D12P_CTX 里的 D12P_DEVCAPS）
 * 与子测试的公共运行器（d12p_run_group：每个适配器建一次 1_0_CORE 设备、依次运行下面的
 * 子测试表、设备被移除后换新设备）。
 *
 * 子测试：
 *   pso_empty   1.2 版、0 个参数、0 个静态采样器的根签名，加上 cs_empty。
 *               空函数、工作组 1×1×1、没有资源，与运行时建设备时的内部计算着色器相同。
 *   pso_rsig    1.0、1.1、1.2 各一个含四类根参数的根签名；恰好 64 个双字须建成；
 *               65 个双字由序列化或 CreateRootSignature 拒绝，两种都记通过并打印 hr。
 *   pso_root    cs_root_uav_raw、cs_root_cbv、cs_root_constants 各一份计算管线状态。
 *               cs_root_cbv 在这里按根 CBV 配对。
 *   pso_loop    与 pso_empty 相同的根签名和着色器，建拆计算管线状态 200 次。
 *               前后打印私有字节数。次数与字节数都不判定，不输出 TEST 行。
 *   pso_tables  五份计算管线状态。根签名都是 1.1 版，每个范围单独占一个描述符表根参数，
 *               可见性 ALL，范围标志与根签名标志都是 NONE，静态采样器 0 个。
 *               cs_table_structured：t0 空间 0 一个 SRV，u0 空间 0 一个 UAV。
 *               cs_table_raw 与 cs_table_typed：都是 u0 空间 0 一个 UAV。类型化与原始的
 *               差别在着色器，根签名的范围类型都是 UAV。
 *               cs_root_cbv：b0 空间 0 一个 CBV，u0 空间 0 一个 UAV。程序寄存器与
 *               pso_root 相同。pso_root 按根 CBV 配对，这里按表里的 CBV 配对。
 *               根描述符与描述符表的差别在根签名。
 *               cs_table_unbounded：t0 空间 1 的 SRV 个数为 0xFFFFFFFF（无界），
 *               另加 u0 空间 0 一个 UAV。无界范围独占一张表。这一份的期望按设备的
 *               资源绑定层级（每台设备查一次 D3D12_FEATURE_D3D12_OPTIONS）选：层级 2
 *               以上须建成管线状态；层级 1 或查询失败时须由 CreateRootSignature 以
 *               E_INVALIDARG 拒绝（无界范围要求层级 2 以上，运行时在调用驱动之前
 *               拒绝），建成或返回别的值记失败。明细行末尾写 binding_tier= 与
 *               expect=<create|reject>，查询失败时再写 tier_hr=。
 *   pso_counter cs_counter。u0 空间 0 一个 UAV。计数器附在这个 UAV 上，根签名不另设范围。
 *   pso_limits  cs_limits。工作组 1024×1×1，groupshared 为 8192 个 uint（32768 字节）。
 *               根签名与 cs_table_raw 相同。
 *   pso_wave    cs_wave。工作组 8×8×1，四条波操作。根签名与 cs_table_raw 相同。
 *   pso_int64   cs_int64。先调用 CheckFeatureSupport 的 D3D12_FEATURE_D3D12_OPTIONS1。
 *               查询失败记失败并写出 hr。查询成功且 Int64ShaderOps 为 0 时打 SKIP，
 *               并打印 WaveOps 与 Int64ShaderOps。Int64ShaderOps 为 1 时再按 u0 的
 *               描述符表建管线状态。
 *
 * 着色器字节是 DXBC 容器全文（d3d12probe_pso_dxil.h）。接口收容器，不取出 DXIL 部分。
 * 设备无法创建时九个子测试都打 SKIP 与建设备的 hr，不计入 RESULT 的 pass 与 fail。
 * pso_int64 因 Int64ShaderOps 为 0 打出的 SKIP 同样不计入。不开窗口，不绘制。根签名与管线状态建完即拆。
 */
#ifndef D12PROBE_PSO_H
#define D12PROBE_PSO_H

#include "d3d12probe_pso_dxil.h"

/* 单 GPU 的 API：CreateRootSignature 与计算管线状态的 node mask 取 0。
 * 运行时改写成驱动看到的节点位。本程序调用的是 API，因此这里保持 0。 */
static const unsigned d12p_pso_loop_n = 200;

/* 第一条失败原因留在 why 里，其后的失败仍打印明细，但不再覆盖原因 */
static void
d12p_pso_keep(char *why, size_t why_sz, const char *msg)
{
   if (why[0] == '\0')
      snprintf(why, why_sz, "%s", msg);
}

static const struct d12p_pso_dxil *
d12p_pso_find(const char *name)
{
   for (unsigned i = 0; i < d12p_pso_dxil_count; i++) {
      if (strcmp(d12p_pso_dxil_table[i].name, name) == 0)
         return &d12p_pso_dxil_table[i];
   }
   return NULL;
}

/* 容器以 DXBC 开头。截短或改过魔数时，运行时不会把它当成着色器容器。 */
static int
d12p_pso_container_ok(const struct d12p_pso_dxil *sh)
{
   return sh != NULL && sh->bytes != NULL && sh->size >= 32 && sh->bytes[0] == 'D' && sh->bytes[1] == 'X' &&
          sh->bytes[2] == 'B' && sh->bytes[3] == 'C';
}

/* 序列化成功后再创建。stage 写出失败发生的一步，供明细行使用。 */
static HRESULT
d12p_pso_open_rs(ID3D12Device *dev, const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc, ID3D12RootSignature **rs,
                 const char **stage)
{
   ID3DBlob *blob = NULL;
   ID3DBlob *err = NULL;
   HRESULT hr;

   *rs = NULL;
   *stage = "serialize";
   hr = D3D12SerializeVersionedRootSignature(desc, &blob, &err);
   if (err != NULL)
      err->lpVtbl->Release(err);
   if (FAILED(hr) || blob == NULL) {
      if (blob != NULL)
         blob->lpVtbl->Release(blob);
      return SUCCEEDED(hr) ? E_FAIL : hr;
   }
   *stage = "create";
   hr = dev->lpVtbl->CreateRootSignature(dev, 0, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob),
                                          &IID_ID3D12RootSignature, (void **)rs);
   blob->lpVtbl->Release(blob);
   if (FAILED(hr) || *rs == NULL) {
      if (*rs != NULL) {
         (*rs)->lpVtbl->Release(*rs);
         *rs = NULL;
      }
      return SUCCEEDED(hr) ? E_FAIL : hr;
   }
   return hr;
}

static HRESULT
d12p_pso_open_cs(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *sh, ID3D12PipelineState **pso)
{
   D3D12_COMPUTE_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.CS.pShaderBytecode = sh->bytes;
   desc.CS.BytecodeLength = sh->size;
   desc.NodeMask = 0;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateComputePipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

static void
d12p_pso_fill_empty(D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_2;
   ver->Desc_1_2.NumParameters = 0;
   ver->Desc_1_2.NumStaticSamplers = 0;
   ver->Desc_1_2.pStaticSamplers = NULL;
   ver->Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
}

/* 1.0 没有范围标志与根描述符标志。四类寄存器互不重叠，序列化才会接受：
 * 描述符表 t0 一个 SRV，根常量 b0 一个双字，根 CBV b1，根 UAV u0。可见性 ALL。 */
static void
d12p_pso_fill_four_v10(D3D12_DESCRIPTOR_RANGE *range, D3D12_ROOT_PARAMETER *params,
                       D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   memset(range, 0, sizeof(*range));
   range->RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range->NumDescriptors = 1;
   range->BaseShaderRegister = 0;
   range->RegisterSpace = 0;
   range->OffsetInDescriptorsFromTableStart = 0;

   memset(params, 0, sizeof(D3D12_ROOT_PARAMETER) * 4);
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[0].DescriptorTable.NumDescriptorRanges = 1;
   params[0].DescriptorTable.pDescriptorRanges = range;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[1].Constants.ShaderRegister = 0;
   params[1].Constants.RegisterSpace = 0;
   params[1].Constants.Num32BitValues = 1;
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[2].Descriptor.ShaderRegister = 1;
   params[2].Descriptor.RegisterSpace = 0;
   params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
   params[3].Descriptor.ShaderRegister = 0;
   params[3].Descriptor.RegisterSpace = 0;
   params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver->Desc_1_0.NumParameters = 4;
   ver->Desc_1_0.pParameters = params;
   ver->Desc_1_0.NumStaticSamplers = 0;
   ver->Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
}

/* 1.1 与 1.2 共用这份参数。两处 Flags 取 NONE。1.2 的静态采样器个数为 0。 */
static void
d12p_pso_fill_four_v11(D3D12_DESCRIPTOR_RANGE1 *range, D3D12_ROOT_PARAMETER1 *params)
{
   memset(range, 0, sizeof(*range));
   range->RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range->NumDescriptors = 1;
   range->BaseShaderRegister = 0;
   range->RegisterSpace = 0;
   range->Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   range->OffsetInDescriptorsFromTableStart = 0;

   memset(params, 0, sizeof(D3D12_ROOT_PARAMETER1) * 4);
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[0].DescriptorTable.NumDescriptorRanges = 1;
   params[0].DescriptorTable.pDescriptorRanges = range;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[1].Constants.ShaderRegister = 0;
   params[1].Constants.RegisterSpace = 0;
   params[1].Constants.Num32BitValues = 1;
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[2].Descriptor.ShaderRegister = 1;
   params[2].Descriptor.RegisterSpace = 0;
   params[2].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
   params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
   params[3].Descriptor.ShaderRegister = 0;
   params[3].Descriptor.RegisterSpace = 0;
   params[3].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
   params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
}

/* 根常量 62 个双字加一个根 CBV（2 个双字）合计 64。nparams 为 3 时再加一张描述符表，合计 65。
 * b0 与 b1 不重叠。版本取 1.1。 */
static void
d12p_pso_fill_cost(D3D12_DESCRIPTOR_RANGE1 *range, D3D12_ROOT_PARAMETER1 *params, unsigned nparams,
                   D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   memset(range, 0, sizeof(*range));
   range->RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range->NumDescriptors = 1;
   range->BaseShaderRegister = 0;
   range->RegisterSpace = 0;
   range->Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   range->OffsetInDescriptorsFromTableStart = 0;

   memset(params, 0, sizeof(D3D12_ROOT_PARAMETER1) * 3);
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[0].Constants.ShaderRegister = 0;
   params[0].Constants.RegisterSpace = 0;
   params[0].Constants.Num32BitValues = 62;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[1].Descriptor.ShaderRegister = 1;
   params[1].Descriptor.RegisterSpace = 0;
   params[1].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[2].DescriptorTable.NumDescriptorRanges = 1;
   params[2].DescriptorTable.pDescriptorRanges = range;
   params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver->Desc_1_1.NumParameters = nparams;
   ver->Desc_1_1.pParameters = params;
   ver->Desc_1_1.NumStaticSamplers = 0;
   ver->Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
}

static void
d12p_pso_empty(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find("cs_empty");
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "container";
   HRESULT hr = E_FAIL;
   char why[160] = "";

   if (!d12p_pso_container_ok(sh)) {
      printf("D12P-PSO a%u test=pso_empty shader=cs_empty stage=container hr=0x%08lx\n", idx, (unsigned long)hr);
      d12p_test("pso_empty", 0, "shader=cs_empty container is not DXBC");
      return;
   }
   d12p_pso_fill_empty(&ver);
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (FAILED(hr) || rs == NULL) {
      printf("D12P-PSO a%u test=pso_empty shader=cs_empty rs=1_2 params=0 stage=%s hr=0x%08lx\n", idx, stage,
             (unsigned long)hr);
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      d12p_test("pso_empty", 0, why);
      return;
   }
   hr = d12p_pso_open_cs(dev, rs, sh, &pso);
   printf("D12P-PSO a%u test=pso_empty shader=cs_empty rs=1_2 params=0 stage=pso hr=0x%08lx\n", idx,
          (unsigned long)hr);
   if (FAILED(hr) || pso == NULL)
      snprintf(why, sizeof(why), "stage=pso hr=0x%08lx", (unsigned long)hr);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   rs->lpVtbl->Release(rs);
   d12p_test("pso_empty", why[0] == '\0', why);
}

static void
d12p_pso_rs_line(unsigned idx, ID3D12Device *dev, const char *version, const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver,
                 char *why, size_t why_sz)
{
   ID3D12RootSignature *rs = NULL;
   const char *stage = "";
   const HRESULT hr = d12p_pso_open_rs(dev, ver, &rs, &stage);
   char msg[160];

   if (FAILED(hr) || rs == NULL) {
      printf("D12P-PSO a%u test=pso_rsig version=%s params=4 stage=%s hr=0x%08lx\n", idx, version, stage,
             (unsigned long)hr);
      snprintf(msg, sizeof(msg), "version=%s stage=%s hr=0x%08lx", version, stage, (unsigned long)hr);
      d12p_pso_keep(why, why_sz, msg);
   } else {
      printf("D12P-PSO a%u test=pso_rsig version=%s params=4 hr=0x%08lx\n", idx, version, (unsigned long)hr);
      rs->lpVtbl->Release(rs);
   }
}

static void
d12p_pso_rsig(unsigned idx, ID3D12Device *dev)
{
   D3D12_DESCRIPTOR_RANGE range10;
   D3D12_ROOT_PARAMETER params10[4];
   D3D12_DESCRIPTOR_RANGE1 range11;
   D3D12_ROOT_PARAMETER1 params11[4];
   D3D12_DESCRIPTOR_RANGE1 cost_range;
   D3D12_ROOT_PARAMETER1 cost_params[3];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   const char *stage = "";
   char why[160] = "";
   char msg[160];
   HRESULT hr;

   d12p_pso_fill_four_v10(&range10, params10, &ver);
   d12p_pso_rs_line(idx, dev, "1_0", &ver, why, sizeof(why));

   d12p_pso_fill_four_v11(&range11, params11);
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 4;
   ver.Desc_1_1.pParameters = params11;
   ver.Desc_1_1.NumStaticSamplers = 0;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   d12p_pso_rs_line(idx, dev, "1_1", &ver, why, sizeof(why));

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_2;
   ver.Desc_1_2.NumParameters = 4;
   ver.Desc_1_2.pParameters = params11;
   ver.Desc_1_2.NumStaticSamplers = 0;
   ver.Desc_1_2.pStaticSamplers = NULL;
   ver.Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   d12p_pso_rs_line(idx, dev, "1_2", &ver, why, sizeof(why));

   d12p_pso_fill_cost(&cost_range, cost_params, 2, &ver);
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (FAILED(hr) || rs == NULL) {
      printf("D12P-PSO a%u test=pso_rsig dwords=64 stage=%s hr=0x%08lx\n", idx, stage, (unsigned long)hr);
      snprintf(msg, sizeof(msg), "dwords=64 stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      d12p_pso_keep(why, sizeof(why), msg);
   } else {
      printf("D12P-PSO a%u test=pso_rsig dwords=64 hr=0x%08lx\n", idx, (unsigned long)hr);
      rs->lpVtbl->Release(rs);
      rs = NULL;
   }

   /* 65 个双字：序列化拒绝或创建拒绝都是通过。两步都成功才记失败。 */
   d12p_pso_fill_cost(&cost_range, cost_params, 3, &ver);
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   printf("D12P-PSO a%u test=pso_rsig dwords=65 stage=%s hr=0x%08lx\n", idx, stage, (unsigned long)hr);
   if (FAILED(hr) || rs == NULL) {
      /* 拒绝即通过 */
   } else {
      snprintf(msg, sizeof(msg), "dwords=65 accepted hr=0x%08lx", (unsigned long)hr);
      d12p_pso_keep(why, sizeof(why), msg);
      rs->lpVtbl->Release(rs);
   }
   d12p_test("pso_rsig", why[0] == '\0', why);
}

/* 根 CBV 与根常量两份着色器把结果写入 u0。加载结果没有写入目标时，dxc 不保留常量缓冲。
 * 因此这两份根签名同时覆盖 u0，否则计算管线状态会被拒绝。 */
static void
d12p_pso_bind_desc(D3D12_ROOT_PARAMETER *params, unsigned nbind, int with_cbv, int with_const, unsigned const_dwords,
                   D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   unsigned n = 0;

   memset(params, 0, sizeof(D3D12_ROOT_PARAMETER) * 2);
   if (with_cbv) {
      params[n].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
      params[n].Descriptor.ShaderRegister = 0;
      params[n].Descriptor.RegisterSpace = 0;
      params[n].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      n++;
   }
   if (with_const) {
      params[n].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
      params[n].Constants.ShaderRegister = 0;
      params[n].Constants.RegisterSpace = 0;
      params[n].Constants.Num32BitValues = const_dwords;
      params[n].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      n++;
   }
   if (n < nbind) {
      params[n].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
      params[n].Descriptor.ShaderRegister = 0;
      params[n].Descriptor.RegisterSpace = 0;
      params[n].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      n++;
   }
   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver->Desc_1_0.NumParameters = n;
   ver->Desc_1_0.pParameters = params;
   ver->Desc_1_0.NumStaticSamplers = 0;
   ver->Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
}

static void
d12p_pso_root_one(unsigned idx, ID3D12Device *dev, const char *shader, int with_cbv, int with_const,
                  unsigned const_dwords, char *why, size_t why_sz)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find(shader);
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "container";
   HRESULT hr = E_FAIL;
   char msg[192];

   if (!d12p_pso_container_ok(sh)) {
      printf("D12P-PSO a%u test=pso_root shader=%s stage=container hr=0x%08lx\n", idx, shader, (unsigned long)hr);
      snprintf(msg, sizeof(msg), "shader=%s stage=container hr=0x%08lx", shader, (unsigned long)hr);
      d12p_pso_keep(why, why_sz, msg);
      return;
   }
   d12p_pso_bind_desc(params, with_cbv || with_const ? 2u : 1u, with_cbv, with_const, const_dwords, &ver);
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (FAILED(hr) || rs == NULL) {
      printf("D12P-PSO a%u test=pso_root shader=%s stage=%s hr=0x%08lx\n", idx, shader, stage, (unsigned long)hr);
      snprintf(msg, sizeof(msg), "shader=%s stage=%s hr=0x%08lx", shader, stage, (unsigned long)hr);
      d12p_pso_keep(why, why_sz, msg);
      return;
   }
   hr = d12p_pso_open_cs(dev, rs, sh, &pso);
   printf("D12P-PSO a%u test=pso_root shader=%s stage=pso hr=0x%08lx\n", idx, shader, (unsigned long)hr);
   if (FAILED(hr) || pso == NULL) {
      snprintf(msg, sizeof(msg), "shader=%s stage=pso hr=0x%08lx", shader, (unsigned long)hr);
      d12p_pso_keep(why, why_sz, msg);
   }
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   rs->lpVtbl->Release(rs);
}

static void
d12p_pso_root(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";

   d12p_pso_root_one(idx, dev, "cs_root_uav_raw", 0, 0, 0, why, sizeof(why));
   d12p_pso_root_one(idx, dev, "cs_root_cbv", 1, 0, 0, why, sizeof(why));
   d12p_pso_root_one(idx, dev, "cs_root_constants", 0, 1, 4, why, sizeof(why));
   d12p_test("pso_root", why[0] == '\0', why);
}

/* 200 次建拆。私有字节数在循环前后各取一次。两次取值与 ok 都只打印。 */
static void
d12p_pso_loop(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find("cs_empty");
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   const char *stage = "container";
   HRESULT rs_hr = E_FAIL;
   unsigned handles = 0;
   unsigned long long before = 0, after = 0;
   unsigned ok = 0;
   unsigned first = 0;
   unsigned long fail_hr = 0;
   int have_fail = 0;
   int opened = 0;

   d12p_proc_usage(&handles, &before);
   if (d12p_pso_container_ok(sh)) {
      d12p_pso_fill_empty(&ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (rs != NULL) {
      opened = 1;
      for (unsigned n = 1; n <= d12p_pso_loop_n; n++) {
         ID3D12PipelineState *pso = NULL;
         const HRESULT hr = d12p_pso_open_cs(dev, rs, sh, &pso);
         if (SUCCEEDED(hr) && pso != NULL) {
            ok++;
            pso->lpVtbl->Release(pso);
            continue;
         }
         if (pso != NULL)
            pso->lpVtbl->Release(pso);
         if (!have_fail) {
            have_fail = 1;
            first = n;
            fail_hr = (unsigned long)hr;
         }
      }
      rs->lpVtbl->Release(rs);
      rs = NULL;
   }
   d12p_proc_usage(&handles, &after);
   (void)handles;
   printf("D12P-PSO a%u test=pso_loop n=%u ok=%u ", idx, d12p_pso_loop_n, ok);
   if (!opened)
      printf("stage=%s hr=0x%08lx ", stage, (unsigned long)rs_hr);
   else if (have_fail)
      printf("first_fail=%u:0x%08lx ", first, fail_hr);
   printf("private_bytes=%llu->%llu\n", before, after);
}

/* 1.1 版描述符表的一个范围。count 为 0xFFFFFFFF 时范围无界。
 * 每个范围单独成一个根参数，因此无界范围独占一张表，不必排在同一张表的其它范围之后。 */
struct d12p_pso_span {
   D3D12_DESCRIPTOR_RANGE_TYPE type;
   unsigned count;
   unsigned reg;
   unsigned space;
};

/* 原始、类型化与带计数器的 UAV 在根签名里都是 UAV 范围。类型与计数器写在着色器里。 */
static const struct d12p_pso_span d12p_pso_uav_u0[] = {
   { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
};

static void
d12p_pso_fill_tables(D3D12_DESCRIPTOR_RANGE1 *ranges, D3D12_ROOT_PARAMETER1 *params, unsigned n,
                     const struct d12p_pso_span *spans, D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   memset(ranges, 0, sizeof(*ranges) * n);
   memset(params, 0, sizeof(*params) * n);
   for (unsigned i = 0; i < n; i++) {
      ranges[i].RangeType = spans[i].type;
      ranges[i].NumDescriptors = spans[i].count;
      ranges[i].BaseShaderRegister = spans[i].reg;
      ranges[i].RegisterSpace = spans[i].space;
      ranges[i].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      ranges[i].OffsetInDescriptorsFromTableStart = 0;
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
      params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver->Desc_1_1.NumParameters = n;
   ver->Desc_1_1.pParameters = params;
   ver->Desc_1_1.NumStaticSamplers = 0;
   ver->Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
}

/* 按若干张单范围描述符表建一份计算管线状态。n 为 1 或 2，与调用处的数组一致。
 * expect_reject 为 0 时根签名与管线状态都须建成。expect_reject 为 1 时
 * CreateRootSignature 须返回 E_INVALIDARG：序列化失败、返回别的值或建成都记失败；
 * 建成时仍建一次管线状态并打印，供判读运行时实际接受到哪一步。
 * tail 追加在每条明细行与失败原因的末尾，为空串或以空格开头。 */
static void
d12p_pso_shader_ex(unsigned idx, ID3D12Device *dev, const char *test, const char *shader,
                   const struct d12p_pso_span *spans, unsigned n, int expect_reject, const char *tail, char *why,
                   size_t why_sz)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find(shader);
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "container";
   HRESULT hr = E_FAIL;
   char msg[192];

   if (n < 1u || n > 2u || !d12p_pso_container_ok(sh)) {
      printf("D12P-PSO a%u test=%s shader=%s stage=container hr=0x%08lx%s\n", idx, test, shader, (unsigned long)hr,
             tail);
      snprintf(msg, sizeof(msg), "shader=%s stage=container hr=0x%08lx%s", shader, (unsigned long)hr, tail);
      d12p_pso_keep(why, why_sz, msg);
      return;
   }
   d12p_pso_fill_tables(ranges, params, n, spans, &ver);
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (FAILED(hr) || rs == NULL) {
      printf("D12P-PSO a%u test=%s shader=%s stage=%s hr=0x%08lx%s\n", idx, test, shader, stage, (unsigned long)hr,
             tail);
      if (expect_reject && strcmp(stage, "create") == 0 && hr == E_INVALIDARG)
         return;
      snprintf(msg, sizeof(msg), "shader=%s stage=%s hr=0x%08lx%s", shader, stage, (unsigned long)hr, tail);
      d12p_pso_keep(why, why_sz, msg);
      return;
   }
   hr = d12p_pso_open_cs(dev, rs, sh, &pso);
   printf("D12P-PSO a%u test=%s shader=%s stage=pso hr=0x%08lx%s\n", idx, test, shader, (unsigned long)hr, tail);
   if (expect_reject) {
      snprintf(msg, sizeof(msg), "shader=%s root signature created, stage=pso hr=0x%08lx%s", shader,
               (unsigned long)hr, tail);
      d12p_pso_keep(why, why_sz, msg);
   } else if (FAILED(hr) || pso == NULL) {
      snprintf(msg, sizeof(msg), "shader=%s stage=pso hr=0x%08lx%s", shader, (unsigned long)hr, tail);
      d12p_pso_keep(why, why_sz, msg);
   }
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   rs->lpVtbl->Release(rs);
}

/* 根签名与管线状态都须建成的一份，明细行不追加字段。 */
static void
d12p_pso_shader(unsigned idx, ID3D12Device *dev, const char *test, const char *shader,
                const struct d12p_pso_span *spans, unsigned n, char *why, size_t why_sz)
{
   d12p_pso_shader_ex(idx, dev, test, shader, spans, n, 0, "", why, why_sz);
}

static void
d12p_pso_tables(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_DEVCAPS *caps = &ctx->caps;
   static const struct d12p_pso_span structured[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   static const struct d12p_pso_span cbv[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   /* 1.1 版把个数的全 1 视为无界。t0 在空间 1，u0 在空间 0。 */
   static const struct d12p_pso_span unbounded[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0xFFFFFFFFu, 0u, 1u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   /* 无界范围要求资源绑定层级 2 以上。层级 1 的每个着色器阶段在描述符表里至多 128 个
    * SRV，运行时在 CreateRootSignature 里以 E_INVALIDARG 拒绝无界 SRV 范围，不调用
    * 驱动；这时期望的结果是这次拒绝。层级查询失败时按层级 1，并写出查询的返回值。 */
   const unsigned tier = d12p_caps_tier(caps);
   const int expect_reject = tier < 2u;
   char tail[80];
   char why[192] = "";

   if (FAILED(caps->opt_hr))
      snprintf(tail, sizeof(tail), " binding_tier=%u expect=reject tier_hr=0x%08lx", tier,
               (unsigned long)caps->opt_hr);
   else
      snprintf(tail, sizeof(tail), " binding_tier=%u expect=%s", tier, expect_reject ? "reject" : "create");

   d12p_pso_shader(idx, dev, "pso_tables", "cs_table_structured", structured, 2, why, sizeof(why));
   d12p_pso_shader(idx, dev, "pso_tables", "cs_table_raw", d12p_pso_uav_u0, 1, why, sizeof(why));
   d12p_pso_shader(idx, dev, "pso_tables", "cs_table_typed", d12p_pso_uav_u0, 1, why, sizeof(why));
   d12p_pso_shader(idx, dev, "pso_tables", "cs_root_cbv", cbv, 2, why, sizeof(why));
   d12p_pso_shader_ex(idx, dev, "pso_tables", "cs_table_unbounded", unbounded, 2, expect_reject, tail, why,
                      sizeof(why));
   d12p_test("pso_tables", why[0] == '\0', why);
}

static void
d12p_pso_counter(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";

   d12p_pso_shader(idx, dev, "pso_counter", "cs_counter", d12p_pso_uav_u0, 1, why, sizeof(why));
   d12p_test("pso_counter", why[0] == '\0', why);
}

static void
d12p_pso_limits(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";

   d12p_pso_shader(idx, dev, "pso_limits", "cs_limits", d12p_pso_uav_u0, 1, why, sizeof(why));
   d12p_test("pso_limits", why[0] == '\0', why);
}

static void
d12p_pso_wave(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";

   d12p_pso_shader(idx, dev, "pso_wave", "cs_wave", d12p_pso_uav_u0, 1, why, sizeof(why));
   d12p_test("pso_wave", why[0] == '\0', why);
}

/* OPTIONS1 查询失败记失败并写出 hr：没有查到能力，不能当作设备不支持 64 位整数。
 * 查询成功且 Int64ShaderOps 为 0：打 SKIP，并打印 WaveOps 与 Int64ShaderOps，不计入
 * pass 与 fail。查询成功且 Int64ShaderOps 为 1 时才建管线状态。 */
static void
d12p_pso_int64(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS1 opt;
   char why[192] = "";
   HRESULT hr;
   unsigned wave;
   unsigned int64;

   memset(&opt, 0, sizeof(opt));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS1, &opt, (UINT)sizeof(opt));
   wave = opt.WaveOps ? 1u : 0u;
   int64 = opt.Int64ShaderOps ? 1u : 0u;
   printf("D12P-PSO a%u test=pso_int64 stage=options1 hr=0x%08lx wave_ops=%u int64=%u\n", idx, (unsigned long)hr, wave,
          int64);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "stage=options1 hr=0x%08lx", (unsigned long)hr);
      d12p_test("pso_int64", 0, why);
      return;
   }
   if (!opt.Int64ShaderOps) {
      printf("TEST %-12s SKIP a%u wave_ops=%u int64=%u\n", "pso_int64", idx, wave, int64);
      return;
   }
   d12p_pso_shader(idx, dev, "pso_int64", "cs_int64", d12p_pso_uav_u0, 1, why, sizeof(why));
   d12p_test("pso_int64", why[0] == '\0', why);
}

/* -pso 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_pso_tests[] = {
   { "pso_empty", d12p_pso_empty, NULL },
   { "pso_rsig", d12p_pso_rsig, NULL },
   { "pso_root", d12p_pso_root, NULL },
   { "pso_loop", d12p_pso_loop, NULL },
   { "pso_tables", NULL, d12p_pso_tables },
   { "pso_counter", d12p_pso_counter, NULL },
   { "pso_limits", d12p_pso_limits, NULL },
   { "pso_wave", d12p_pso_wave, NULL },
   { "pso_int64", d12p_pso_int64, NULL },
};
static const D12P_GROUP d12p_pso_group = {
   d12p_pso_tests, (unsigned)(sizeof(d12p_pso_tests) / sizeof(d12p_pso_tests[0])), NULL,
};

#endif

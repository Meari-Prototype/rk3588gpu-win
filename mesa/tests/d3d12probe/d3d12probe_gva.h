/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_gva.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-MEM-GVA
 *
 * d3d12probe 的 -gva 组（模块文档 docs\d3d12\memory\gpu-va\）：应用堆的 GPU 地址从
 * PanVK 的数据窗取，不再挤在每台设备 4064 MiB 的首窗里。文明 6 加载时首窗用尽并碎成
 * 404 段、最大 24.4 MiB，一块 126.2 MiB 的堆取不到地址而返回 E_OUTOFMEMORY；本组在
 * 板上重现那两种形态。
 *
 * 本文件由 d3d12probe.c 在 -mem、-pso、-cmd 与 -compute 之后包含一次，不单独编译：
 * 用那里的缓冲建法（d12p_buffer_desc、d12p_buffer_create）、根签名与管线状态
 * （d12p_pso_open_rs、d12p_pso_open_cs）、转换屏障（d12p_compute_transition）、执行与
 * 等待（d12p_cmd_execute_wait）与子测试的公共运行器（d12p_run_group：1_0_CORE 设备，
 * 只有计算与拷贝队列，不开窗口、不出画面）。
 *
 * 子测试：
 *   gva_high  按 512 MiB 一块建默认堆（ALLOW_ONLY_BUFFERS | CREATE_NOT_RESIDENT |
 *             CREATE_NOT_ZEROED），建到 11 块共 5.5 GiB；第一块就被拒时改按 256 MiB 一块、
 *             不带 CREATE_NOT_RESIDENT 建到 5 GiB（not_resident=0）。每块堆在偏移 0 放一个
 *             整堆大小的缓冲取 GPU 地址，打出建成块数、第一次失败、地址范围、落在首窗之上
 *             （地址 >= 0x200000000）的块数与 4 GiB 窗数。再选地址最高的一块 MakeResident，
 *             在偏移 0 与末尾前 64 KiB 各放一段 64 KiB 的缓冲 A、B：上传堆 -> A 的
 *             CopyBufferRegion，计算着色器经根 SRV t0 读 A、经根 UAV u0 写 B，再把 A、B 拷进
 *             回读堆逐个双字比对。判：全部建成、拷贝与计算读回都对，且（不是 -warp 时）
 *             至少一块落在首窗之上。旧驱动包在第 8 块（约 4 GiB）处 first_fail_hr=0x8007000e。
 *   gva_frag  按 1、2、3、5、8、13、21、24 MiB 循环建默认堆到 3.9 GiB 或第一次失败，拆掉
 *             偶数号造出不大于 24 MiB 的空洞，再建一块 0x7E30000 字节（126.19 MiB）的上传堆
 *             并放一个缓冲取地址；重复 3 轮，每轮都全部拆完。判：3 轮的大堆都建成。旧包上
 *             第 1 轮的大堆可能回 0x8007000e（文明 6 的失败形态），但不一定：旧包首窗
 *             4064 MiB 减 3.9 GiB 约 180 MiB，扣掉内部对象后仍可能留得下 126 MiB 的连续
 *             空洞。新驱动上小堆约 3882 MiB 全落在同一个数据窗（板上是第 2 个），大堆放进同一窗没用过的
 *             约 214 MiB 里，本项核的是"大堆建得出"，不是在碎片里取址。
 *
 * 明细行前缀 D12P-GVA a<序号> test=<子测试名>，每项一行 TEST <名> PASS|FAIL|SKIP。
 * 32 位进程整组 SKIP（reason=wow32：32 位进程的地址空间放不下这么多映射，且 x86 档不是
 * 文明 6 用的那一份）。-warp 时地址只记录、不判（WARP 的地址与本驱动的窗无关）。
 *
 * 内存保护：开发板只有 12 GB 且维护者在用。每建一块堆之前查 GlobalMemoryStatusEx：可用
 * 物理内存低于 2 GiB，或可用提交低于"这块堆加 2 GiB"时停止建堆，打
 * stopped=low_memory avail_phys_mib=… avail_commit_mib=…，本项 SKIP（reason=low_memory）。
 * 开头、建满、拆完三个时刻各打一次 avail_phys_mib 与 avail_commit_mib。
 */
#ifndef D3D12PROBE_GVA_H
#define D3D12PROBE_GVA_H

#include "d3d12probe_gva_dxil.h"

#define D12P_GVA_MIB (1024ull * 1024ull)
#define D12P_GVA_GIB (1024ull * D12P_GVA_MIB)
/* 首窗之上：PanVK 的首窗是 [0x100000000, 0x200000000)，数据窗从 0x200000000 起 */
#define D12P_GVA_HIGH_VA 0x200000000ull
#define D12P_GVA_SEG (64ull * 1024ull)   /* A、B 两段各 64 KiB */
#define D12P_GVA_HIGH_MAX 20u            /* gva_high 最多的块数（256 MiB 退路 20 块） */
#define D12P_GVA_FRAG_MAX 1024u          /* gva_frag 一轮最多的小堆数 */
#define D12P_GVA_BIG_BYTES 0x7E30000ull  /* 文明 6 失败的那块堆：126.19 MiB */
#define D12P_GVA_RESERVE (2ull * D12P_GVA_GIB)

/* 32 位进程不跑本组 */
#if defined(_M_IX86)
#define D12P_GVA_WOW32 1
#else
#define D12P_GVA_WOW32 0
#endif

/* 系统内存的两项读数（MiB）。取不到时两项都是 0。 */
static void
d12p_gva_mem(UINT64 *avail_phys_mib, UINT64 *avail_commit_mib)
{
   MEMORYSTATUSEX ms;

   memset(&ms, 0, sizeof(ms));
   ms.dwLength = sizeof(ms);
   *avail_phys_mib = 0;
   *avail_commit_mib = 0;
   if (GlobalMemoryStatusEx(&ms)) {
      *avail_phys_mib = ms.ullAvailPhys / D12P_GVA_MIB;
      *avail_commit_mib = ms.ullAvailPageFile / D12P_GVA_MIB;
   }
}

/* 三个时刻（start、full、freed）各打一行内存读数 */
static void
d12p_gva_mem_line(unsigned idx, const char *test, const char *when)
{
   UINT64 phys, commit;

   d12p_gva_mem(&phys, &commit);
   printf("D12P-GVA a%u test=%s when=%s avail_phys_mib=%llu avail_commit_mib=%llu\n", idx, test, when,
          (unsigned long long)phys, (unsigned long long)commit);
}

/* 建下一块 bytes 字节的堆之前查内存。够用回 1；不够时打 stopped=low_memory 一行，回 0。
 * 读不到内存状态时按够用处理（读数 0 不当作内存不足）。 */
static int
d12p_gva_mem_ok(unsigned idx, const char *test, UINT64 bytes)
{
   MEMORYSTATUSEX ms;

   memset(&ms, 0, sizeof(ms));
   ms.dwLength = sizeof(ms);
   if (!GlobalMemoryStatusEx(&ms))
      return 1;
   if (ms.ullAvailPhys >= D12P_GVA_RESERVE && ms.ullAvailPageFile >= bytes + D12P_GVA_RESERVE)
      return 1;
   printf("D12P-GVA a%u test=%s stopped=low_memory avail_phys_mib=%llu avail_commit_mib=%llu next_mib=%llu\n",
          idx, test, (unsigned long long)(ms.ullAvailPhys / D12P_GVA_MIB),
          (unsigned long long)(ms.ullAvailPageFile / D12P_GVA_MIB), (unsigned long long)(bytes / D12P_GVA_MIB));
   return 0;
}

/* 建一块堆：type 为默认或上传堆，不可见节点掩码取 1；not_resident 非 0 时带
 * CREATE_NOT_RESIDENT，buffers_only 非 0 时带 ALLOW_ONLY_BUFFERS，默认堆另带
 * CREATE_NOT_ZEROED。 */
static HRESULT
d12p_gva_heap(ID3D12Device *dev, UINT64 bytes, D3D12_HEAP_TYPE type, int not_resident, ID3D12Heap **out)
{
   D3D12_HEAP_DESC desc;

   *out = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = bytes;
   desc.Properties.Type = type;
   desc.Properties.CreationNodeMask = 1;
   desc.Properties.VisibleNodeMask = 1;
   desc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
   if (not_resident)
      desc.Flags |= D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT;
   if (type == D3D12_HEAP_TYPE_DEFAULT)
      desc.Flags |= D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
   return dev->lpVtbl->CreateHeap(dev, &desc, &IID_ID3D12Heap, (void **)out);
}

/* 在堆的 offset 处放一个 bytes 字节的缓冲 */
static HRESULT
d12p_gva_placed(ID3D12Device *dev, ID3D12Heap *heap, UINT64 offset, UINT64 bytes, D3D12_RESOURCE_FLAGS flags,
                D3D12_RESOURCE_STATES state, ID3D12Resource **out)
{
   D3D12_RESOURCE_DESC desc;

   *out = NULL;
   d12p_buffer_desc(&desc, bytes, flags);
   return dev->lpVtbl->CreatePlacedResource(dev, heap, offset, &desc, state, NULL, &IID_ID3D12Resource,
                                            (void **)out);
}

/* A 段第 j 个双字的图样：与 A 的地址相关，地址不对时读回的值也不对 */
static UINT32
d12p_gva_pattern(UINT64 a_va, UINT32 j)
{
   return (UINT32)(a_va >> 16) ^ (j * 0x9E3779B1u) ^ 0x5A5A0000u;
}

/* 计算着色器对 A 的第 j 个双字 v 写进 B 的值（gva_root_copy.hlsl） */
static UINT32
d12p_gva_transform(UINT32 v, UINT32 j)
{
   return (v ^ 0xA5A5A5A5u) + j;
}

/* gva_root_copy 的根签名与管线状态：0 号是根 SRV t0，1 号是根 UAV u0（1.0 版根签名） */
static HRESULT
d12p_gva_open_pso(ID3D12Device *dev, ID3D12RootSignature **rs, ID3D12PipelineState **pso, const char **stage)
{
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (!d12p_pso_container_ok(&d12p_gva_dxil_table[0]))
      return E_FAIL;
   memset(params, 0, sizeof(params));
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
   params[0].Descriptor.ShaderRegister = 0;
   params[0].Descriptor.RegisterSpace = 0;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
   params[1].Descriptor.ShaderRegister = 0;
   params[1].Descriptor.RegisterSpace = 0;
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 2;
   ver.Desc_1_0.pParameters = params;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, &d12p_gva_dxil_table[0], pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return hr;
}

/* gva_high 第 3 步：在 heap 上放 A（偏移 0）与 B（末尾前 64 KiB），上传 -> A 的拷贝，
 * 计算着色器 A -> B，A、B -> 回读，逐个双字比对。why 为空时写第一条失败原因。 */
static void
d12p_gva_high_rw(unsigned idx, ID3D12Device *dev, ID3D12Heap *heap, UINT64 heap_bytes, int *copy_ok, int *cs_ok,
                 char *why, size_t whysz)
{
   const UINT32 dwords = (UINT32)(D12P_GVA_SEG / 4u);
   ID3D12Resource *a = NULL, *b = NULL, *up = NULL, *rb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12Pageable *pageable = (ID3D12Pageable *)heap;
   D12P_CMD_RUN run;
   const char *stage = "";
   UINT64 a_va = 0, b_va = 0;
   UINT64 mismatch_a = 0, mismatch_b = 0;
   HRESULT hr;

   *copy_ok = 0;
   *cs_ok = 0;
   hr = dev->lpVtbl->MakeResident(dev, 1, &pageable);
   if (FAILED(hr)) {
      snprintf(why, whysz, "MakeResident hr=0x%08lx", (unsigned long)hr);
      goto out;
   }
   hr = d12p_gva_placed(dev, heap, 0, D12P_GVA_SEG, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, &a);
   if (SUCCEEDED(hr))
      hr = d12p_gva_placed(dev, heap, heap_bytes - D12P_GVA_SEG, D12P_GVA_SEG,
                           D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON, &b);
   if (FAILED(hr) || a == NULL || b == NULL) {
      snprintf(why, whysz, "placed A/B hr=0x%08lx", (unsigned long)hr);
      goto out;
   }
   a_va = a->lpVtbl->GetGPUVirtualAddress(a);
   b_va = b->lpVtbl->GetGPUVirtualAddress(b);
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_GVA_SEG, D3D12_RESOURCE_FLAG_NONE, &up);
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 2u * D12P_GVA_SEG, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (FAILED(hr) || up == NULL || rb == NULL) {
      snprintf(why, whysz, "upload/readback hr=0x%08lx", (unsigned long)hr);
      goto out;
   }
   {
      D3D12_RANGE none = { 0, 0 };
      UINT32 *p = NULL;

      hr = up->lpVtbl->Map(up, 0, &none, (void **)&p);
      if (FAILED(hr) || p == NULL) {
         snprintf(why, whysz, "map upload hr=0x%08lx", (unsigned long)hr);
         goto out;
      }
      for (UINT32 j = 0; j < dwords; j++)
         p[j] = d12p_gva_pattern(a_va, j);
      up->lpVtbl->Unmap(up, 0, NULL);
   }
   hr = d12p_gva_open_pso(dev, &rs, &pso, &stage);
   if (FAILED(hr)) {
      snprintf(why, whysz, "root signature/pso stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      goto out;
   }
   hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &q);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &IID_ID3D12CommandAllocator,
                                                (void **)&alloc);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, pso,
                                          &IID_ID3D12GraphicsCommandList, (void **)&cl);
   if (FAILED(hr) || q == NULL || alloc == NULL || cl == NULL) {
      snprintf(why, whysz, "compute queue/list hr=0x%08lx", (unsigned long)hr);
      goto out;
   }
   /* 上传 -> A（A 从 COMMON 隐式提升为 COPY_DEST），A 转为根 SRV 可读；B 转为 UAV */
   cl->lpVtbl->CopyBufferRegion(cl, a, 0, up, 0, D12P_GVA_SEG);
   d12p_compute_transition(cl, a, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   d12p_compute_transition(cl, b, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   cl->lpVtbl->SetComputeRootSignature(cl, rs);
   cl->lpVtbl->SetComputeRootShaderResourceView(cl, 0, a_va);
   cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 1, b_va);
   cl->lpVtbl->Dispatch(cl, dwords / 64u, 1, 1);
   d12p_compute_transition(cl, a, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
   d12p_compute_transition(cl, b, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, 0, a, 0, D12P_GVA_SEG);
   cl->lpVtbl->CopyBufferRegion(cl, rb, D12P_GVA_SEG, b, 0, D12P_GVA_SEG);
   hr = cl->lpVtbl->Close(cl);
   if (FAILED(hr)) {
      snprintf(why, whysz, "close hr=0x%08lx", (unsigned long)hr);
      goto out;
   }
   d12p_cmd_execute_wait(dev, q, cl, &run);
   if (FAILED(run.fence_hr) || FAILED(run.signal_hr) || FAILED(run.set_hr) || run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "execute", &run);
      goto out;
   }
   {
      D3D12_RANGE all = { 0, (SIZE_T)(2u * D12P_GVA_SEG) };
      D3D12_RANGE none = { 0, 0 };
      const UINT32 *p = NULL;

      hr = rb->lpVtbl->Map(rb, 0, &all, (void **)&p);
      if (FAILED(hr) || p == NULL) {
         snprintf(why, whysz, "map readback hr=0x%08lx", (unsigned long)hr);
         goto out;
      }
      for (UINT32 j = 0; j < dwords; j++) {
         const UINT32 want_a = d12p_gva_pattern(a_va, j);

         if (p[j] != want_a)
            mismatch_a++;
         if (p[dwords + j] != d12p_gva_transform(want_a, j))
            mismatch_b++;
      }
      rb->lpVtbl->Unmap(rb, 0, &none);
   }
   *copy_ok = mismatch_a == 0;
   *cs_ok = mismatch_b == 0;
   if (!*copy_ok && why[0] == '\0')
      snprintf(why, whysz, "copy to A read back %llu wrong dwords", (unsigned long long)mismatch_a);
   if (!*cs_ok && why[0] == '\0')
      snprintf(why, whysz, "root SRV/UAV compute wrote %llu wrong dwords to B", (unsigned long long)mismatch_b);
out:
   printf("D12P-GVA a%u test=gva_high step=rw copy_ok=%d cs_ok=%d a_va=0x%llx b_va=0x%llx mismatch=%llu "
          "mismatch_a=%llu mismatch_b=%llu device_removed=0x%08lx\n",
          idx, *copy_ok, *cs_ok, (unsigned long long)a_va, (unsigned long long)b_va,
          (unsigned long long)(mismatch_a + mismatch_b), (unsigned long long)mismatch_a,
          (unsigned long long)mismatch_b, (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (b != NULL)
      b->lpVtbl->Release(b);
   if (a != NULL)
      a->lpVtbl->Release(a);
}

/* gva_high：建满之后看地址落在哪里，再在地址最高的一块上做拷贝与根描述符的计算 */
static void
d12p_gva_high(unsigned idx, ID3D12Device *dev)
{
   ID3D12Heap *heaps[D12P_GVA_HIGH_MAX];
   ID3D12Resource *bufs[D12P_GVA_HIGH_MAX];
   UINT64 vas[D12P_GVA_HIGH_MAX];
   UINT64 heap_bytes = 512ull * D12P_GVA_MIB;
   unsigned planned = 11u;
   int not_resident = 1;
   unsigned created = 0;
   int first_fail_index = -1;
   HRESULT first_fail_hr = S_OK;
   UINT64 min_va = ~0ull, max_va = 0;
   unsigned high = 0, windows = 0, top = 0;
   int stopped = 0, copy_ok = 0, cs_ok = 0;
   char why[256] = "";

   if (!d12p_only_want("gva_high")) {
      d12p_test_skip("gva_high", idx, "not_selected");
      return;
   }
   if (D12P_GVA_WOW32) {
      d12p_test_skip("gva_high", idx, "wow32");
      return;
   }
   memset(heaps, 0, sizeof(heaps));
   memset(bufs, 0, sizeof(bufs));
   memset(vas, 0, sizeof(vas));
   d12p_gva_mem_line(idx, "gva_high", "start");

   for (unsigned i = 0; i < planned; i++) {
      HRESULT hr;

      if (!d12p_gva_mem_ok(idx, "gva_high", heap_bytes)) {
         stopped = 1;
         break;
      }
      hr = d12p_gva_heap(dev, heap_bytes, D3D12_HEAP_TYPE_DEFAULT, not_resident, &heaps[i]);
      /* 第一块就被拒（运行时或驱动不收 CREATE_NOT_RESIDENT）：改按 256 MiB、不带这一位建到 5 GiB */
      if (i == 0 && not_resident && hr != E_OUTOFMEMORY && (FAILED(hr) || heaps[i] == NULL)) {
         printf("D12P-GVA a%u test=gva_high not_resident=0 first_hr=0x%08lx\n", idx, (unsigned long)hr);
         not_resident = 0;
         heap_bytes = 256ull * D12P_GVA_MIB;
         planned = D12P_GVA_HIGH_MAX;
         hr = d12p_gva_heap(dev, heap_bytes, D3D12_HEAP_TYPE_DEFAULT, 0, &heaps[i]);
      }
      if (SUCCEEDED(hr) && heaps[i] != NULL)
         hr = d12p_gva_placed(dev, heaps[i], 0, heap_bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON,
                              &bufs[i]);
      if (FAILED(hr) || heaps[i] == NULL || bufs[i] == NULL) {
         first_fail_index = (int)i;
         first_fail_hr = FAILED(hr) ? hr : E_FAIL;
         if (bufs[i] != NULL)
            bufs[i]->lpVtbl->Release(bufs[i]);
         if (heaps[i] != NULL)
            heaps[i]->lpVtbl->Release(heaps[i]);
         bufs[i] = NULL;
         heaps[i] = NULL;
         break;
      }
      vas[i] = bufs[i]->lpVtbl->GetGPUVirtualAddress(bufs[i]);
      printf("D12P-GVA a%u test=gva_high heap=%u size_mib=%llu va=0x%llx\n", idx, i,
             (unsigned long long)(heap_bytes / D12P_GVA_MIB), (unsigned long long)vas[i]);
      created++;
   }

   for (unsigned i = 0; i < created; i++) {
      int seen = 0;

      if (vas[i] < min_va)
         min_va = vas[i];
      if (vas[i] > max_va) {
         max_va = vas[i];
         top = i;
      }
      if (vas[i] >= D12P_GVA_HIGH_VA)
         high++;
      for (unsigned j = 0; j < i; j++)
         seen |= (vas[j] >> 32) == (vas[i] >> 32);
      if (!seen)
         windows++;
   }
   printf("D12P-GVA a%u test=gva_high created=%u planned=%u not_resident=%d first_fail_index=%d "
          "first_fail_hr=0x%08lx total_mib=%llu min_va=0x%llx max_va=0x%llx high=%u windows=%u judged=%d\n",
          idx, created, planned, not_resident, first_fail_index, (unsigned long)first_fail_hr,
          (unsigned long long)(created * (heap_bytes / D12P_GVA_MIB)),
          (unsigned long long)(created ? min_va : 0), (unsigned long long)max_va, high, windows, g_warp ? 0 : 1);
   d12p_gva_mem_line(idx, "gva_high", "full");

   if (created > 0 && !stopped)
      d12p_gva_high_rw(idx, dev, heaps[top], heap_bytes, &copy_ok, &cs_ok, why, sizeof(why));

   for (unsigned i = created; i-- > 0;) {
      if (bufs[i] != NULL)
         bufs[i]->lpVtbl->Release(bufs[i]);
      if (heaps[i] != NULL)
         heaps[i]->lpVtbl->Release(heaps[i]);
   }
   d12p_gva_mem_line(idx, "gva_high", "freed");

   if (stopped) {
      d12p_test_skip("gva_high", idx, "low_memory");
      return;
   }
   if (created != planned && why[0] == '\0')
      snprintf(why, sizeof(why), "created %u of %u heaps of %llu MiB: heap %d hr=0x%08lx", created, planned,
               (unsigned long long)(heap_bytes / D12P_GVA_MIB), first_fail_index, (unsigned long)first_fail_hr);
   if (!g_warp && high == 0 && why[0] == '\0')
      snprintf(why, sizeof(why), "no heap above the first window: max_va=0x%llx", (unsigned long long)max_va);
   d12p_test("gva_high", created == planned && copy_ok && cs_ok && (g_warp || high >= 1), why);
}

/* gva_frag 的小堆大小循环（MiB） */
static const unsigned d12p_gva_frag_mib[8] = { 1, 2, 3, 5, 8, 13, 21, 24 };

/* gva_frag：小堆建满、拆一半造空洞，再要一块 126.19 MiB 的上传堆；三轮 */
static void
d12p_gva_frag(unsigned idx, ID3D12Device *dev)
{
   static ID3D12Heap *smalls[D12P_GVA_FRAG_MAX];
   const UINT64 cap = 3900ull * D12P_GVA_MIB; /* 3.9 GiB 按 3900 MiB 计 */
   int not_resident = 1;
   int stopped = 0;
   unsigned big_ok = 0;
   char why[256] = "";

   if (!d12p_only_want("gva_frag")) {
      d12p_test_skip("gva_frag", idx, "not_selected");
      return;
   }
   if (D12P_GVA_WOW32) {
      d12p_test_skip("gva_frag", idx, "wow32");
      return;
   }
   d12p_gva_mem_line(idx, "gva_frag", "start");

   for (unsigned round = 1; round <= 3 && !stopped; round++) {
      unsigned n = 0, freed = 0;
      UINT64 total = 0;
      HRESULT small_hr = S_OK, big_hr = E_FAIL;
      ID3D12Heap *big = NULL;
      ID3D12Resource *big_buf = NULL;
      UINT64 big_va = 0;

      memset(smalls, 0, sizeof(smalls));
      while (n < D12P_GVA_FRAG_MAX) {
         const UINT64 bytes = (UINT64)d12p_gva_frag_mib[n % 8u] * D12P_GVA_MIB;
         HRESULT hr;

         if (total + bytes > cap)
            break;
         if (!d12p_gva_mem_ok(idx, "gva_frag", bytes)) {
            stopped = 1;
            break;
         }
         hr = d12p_gva_heap(dev, bytes, D3D12_HEAP_TYPE_DEFAULT, not_resident, &smalls[n]);
         if (n == 0 && round == 1 && not_resident && hr != E_OUTOFMEMORY && (FAILED(hr) || smalls[n] == NULL)) {
            printf("D12P-GVA a%u test=gva_frag not_resident=0 first_hr=0x%08lx\n", idx, (unsigned long)hr);
            not_resident = 0;
            hr = d12p_gva_heap(dev, bytes, D3D12_HEAP_TYPE_DEFAULT, 0, &smalls[n]);
         }
         if (FAILED(hr) || smalls[n] == NULL) {
            small_hr = FAILED(hr) ? hr : E_FAIL;
            smalls[n] = NULL;
            break;
         }
         total += bytes;
         n++;
      }
      /* 拆掉偶数号：留下的奇数号把空洞隔开，空洞不大于 24 MiB */
      for (unsigned i = 0; i < n; i += 2) {
         if (smalls[i] != NULL) {
            smalls[i]->lpVtbl->Release(smalls[i]);
            smalls[i] = NULL;
            freed++;
         }
      }
      if (!stopped && d12p_gva_mem_ok(idx, "gva_frag", D12P_GVA_BIG_BYTES)) {
         big_hr = d12p_gva_heap(dev, D12P_GVA_BIG_BYTES, D3D12_HEAP_TYPE_UPLOAD, not_resident, &big);
         if (FAILED(big_hr) && not_resident && big_hr != E_OUTOFMEMORY) {
            printf("D12P-GVA a%u test=gva_frag round=%u big_not_resident=0 first_hr=0x%08lx\n", idx, round,
                   (unsigned long)big_hr);
            big_hr = d12p_gva_heap(dev, D12P_GVA_BIG_BYTES, D3D12_HEAP_TYPE_UPLOAD, 0, &big);
         }
         if (SUCCEEDED(big_hr) && big != NULL)
            big_hr = d12p_gva_placed(dev, big, 0, D12P_GVA_BIG_BYTES, D3D12_RESOURCE_FLAG_NONE,
                                     D3D12_RESOURCE_STATE_GENERIC_READ, &big_buf);
         if (SUCCEEDED(big_hr) && big_buf != NULL)
            big_va = big_buf->lpVtbl->GetGPUVirtualAddress(big_buf);
         else if (SUCCEEDED(big_hr))
            big_hr = E_FAIL;
      } else {
         stopped = 1;
      }
      printf("D12P-GVA a%u test=gva_frag round=%u small_created=%u small_total_mib=%llu small_fail_hr=0x%08lx "
             "small_freed=%u big_hr=0x%08lx big_va=0x%llx big_high=%d not_resident=%d\n",
             idx, round, n, (unsigned long long)(total / D12P_GVA_MIB), (unsigned long)small_hr, freed,
             (unsigned long)big_hr, (unsigned long long)big_va, big_va >= D12P_GVA_HIGH_VA ? 1 : 0, not_resident);
      if (round == 1)
         d12p_gva_mem_line(idx, "gva_frag", "full");
      if (!stopped) {
         if (SUCCEEDED(big_hr) && big_buf != NULL)
            big_ok++;
         else if (why[0] == '\0')
            snprintf(why, sizeof(why), "round %u: the 0x7E30000-byte upload heap after %u small heaps (%u freed) "
                     "hr=0x%08lx", round, n, freed, (unsigned long)big_hr);
      }
      if (big_buf != NULL)
         big_buf->lpVtbl->Release(big_buf);
      if (big != NULL)
         big->lpVtbl->Release(big);
      for (unsigned i = n; i-- > 0;) {
         if (smalls[i] != NULL) {
            smalls[i]->lpVtbl->Release(smalls[i]);
            smalls[i] = NULL;
         }
      }
   }
   d12p_gva_mem_line(idx, "gva_frag", "freed");

   if (stopped) {
      d12p_test_skip("gva_frag", idx, "low_memory");
      return;
   }
   d12p_test("gva_frag", big_ok == 3u, why);
}

/* -gva 的两个子测试，按运行次序 */
static const D12P_SUBTEST d12p_gva_tests[] = {
   { "gva_high", d12p_gva_high, NULL },
   { "gva_frag", d12p_gva_frag, NULL },
};
static const D12P_GROUP d12p_gva_group = {
   d12p_gva_tests, (unsigned)(sizeof(d12p_gva_tests) / sizeof(d12p_gva_tests[0])), NULL,
};

#endif /* D3D12PROBE_GVA_H */

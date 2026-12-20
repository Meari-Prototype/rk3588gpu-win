/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_ebar.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-P12X
 *
 * d3d12probe 的 -ebar 组（文档 docs\d3d12\testing\probe-12x\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具与 d3d12probe_gfx.h、d3d12probe_draw.h 之后包含
 * 一次，不单独编译。用那里的判定计数（g_pass、g_fail）、建设备与查能力（d12p_create12、
 * d12p_devcaps、d12p_caps_core_only）、子测试之间换设备（d12p_gfx_ensure_device）、
 * 队列与列表（d12p_compute_pass_create）、执行与等待（d12p_cmd_execute_wait）、
 * 描述符堆（d12p_tex_desc_heap、d12p_tex_desc_slot）、根签名与计算管线状态
 * （d12p_pso_fill_empty、d12p_pso_open_rs、d12p_pso_open_cs）、图形管线状态用的缺省状态
 * （d12p_gfx_default_*）与视口、裁剪框（d12p_draw_viewport、d12p_draw_scissor）。
 *
 * 整组只在设备报增强屏障（D3D12_FEATURE_D3D12_OPTIONS12 的 EnhancedBarriersSupported）时
 * 运行：每个目标适配器建一次 11_0 设备（按子测试使用直接、计算或复制队列），第一行打印
 * D12P-EBAR a<n> enhanced_barriers=<0|1>。不支持、或在一张临时列表上取不到
 * ID3D12GraphicsCommandList7 时整组一行 D12P-EBAR a<n> SKIP
 * reason=enhanced_barriers_not_supported，不计入 RESULT；取不到 ID3D12Device10（建带初始
 * 布局的资源要用）时整组一行 SKIP reason=device10_unavailable。适配器最高只到核心级或
 * 给了 -core 时整组 SKIP reason=core_level，设备建不成时 SKIP reason=device_create_11_0。
 *
 * 七项，每项一行 D12P-EBAR a<n> test=<名> PASS|FAIL|SKIP <详情>：
 *   buffer_uav_to_srv 计算着色器把 i*3+1 写进 uav_write（1024 个 uint）；缓冲屏障
 *                     COMPUTE_SHADING/UNORDERED_ACCESS → COMPUTE_SHADING/SHADER_RESOURCE；
 *                     第二个着色器把它当 SRV 读、乘 2 写进 uav_read；缓冲屏障到
 *                     COPY/COPY_SOURCE；拷进回读缓冲逐元素比对。
 *   global_uav        同一个 UAV 上两次派发：第一次写 i*3+1，第二次加 1，中间一个全局
 *                     屏障（两侧都是 COMPUTE_SHADING/UNORDERED_ACCESS）。期望 i*3+2。
 *   texture_rt_to_srv 64×64 的 R32G32_UINT 渲染目标，像素着色器把像素坐标（列、行）
 *                     写进两个通道；纹理屏障 RENDER_TARGET → SHADER_RESOURCE
 *                     （SyncBefore = RENDER_TARGET、SyncAfter = COMPUTE_SHADING）；
 *                     计算着色器 Load 纹理，把 列*100+行 写进 UAV 缓冲，比对 4096 个元素。
 *   subresource_range 4 级 mip 的 64×64 R8G8B8A8_UNORM 纹理建在 COPY_DEST 布局，从上传
 *                     缓冲只拷进 mip 2；纹理屏障只对 mip 2（{2, 1, 0, 1, 0, 1}）
 *                     COPY_DEST → COPY_SOURCE；拷回逐字节比对。
 *   aliased_discard   资源堆层级 2 的堆上偏移 0 放 64 KiB 缓冲与 64×64 渲染目标纹理；
 *                     先把上传缓冲的伪随机字节拷进放置缓冲；缓冲屏障
 *                     COPY/COPY_DEST → NONE/NO_ACCESS；纹理屏障
 *                     NONE/NO_ACCESS/UNDEFINED → RENDER_TARGET/RENDER_TARGET/RENDER_TARGET
 *                     带 D3D12_TEXTURE_BARRIER_FLAG_DISCARD；整幅画一个常量颜色；
 *                     RENDER_TARGET → COPY_SOURCE；拷进回读缓冲逐像素比对。资源堆层级
 *                     不是 2 时 SKIP reason=heap_tier1。
 *   aliased_discard_compute 计算列表与普通堆：旧数据先写进同偏移的放置缓冲，缓冲停用后
 *                     以 DISCARD 的 UNDEFINED → COPY_SOURCE 屏障激活 D32_FLOAT 深度模板
 *                     纹理 B，再把整张 B 复制进回读缓冲。
 *   aliased_discard_copy 复制列表与只纹理堆：伪随机字节按 A 的足迹写进带 RT 标志的纹理 A，
 *                     停用它后以 UNDEFINED → COMMON 的 DISCARD 屏障激活同种深度模板纹理 B，
 *                     再把整张 B 复制进回读缓冲。所有适配器都用 ALLOW_ONLY_RT_DS_TEXTURES
 *                     堆。两项打印行内字节数与非零字节数，不按非零字节数判定。
 *
 * 期望值都在探针里按同一输入用 C 算出：缓冲的期望按元素下标算，纹理的期望按像素坐标算。
 * 回读比对的失败行写第一个不符的下标（纹理写列、行）、期望与实际。不开窗口，不绘制
 * 屏幕内容；组末的 RESULT 行由 main 打印。
 */
#ifndef D12PROBE_EBAR_H
#define D12PROBE_EBAR_H

#include "d3d12probe_ebar_dxil.h"

/* buffer_uav_to_srv 与 global_uav 的缓冲元素数（工作组 64 个线程，派发 16 组） */
#define D12P_EBAR_UAV_COUNT 1024u
/* 纹理与按像素坐标比对的边长（64×64 个像素） */
#define D12P_EBAR_TEX_SIZE 64u
#define D12P_EBAR_TEX_PIXELS (D12P_EBAR_TEX_SIZE * D12P_EBAR_TEX_SIZE)
/* subresource_range 的 mip 数与只拷的 mip 下标、该 mip 的边长 */
#define D12P_EBAR_MIP_COUNT 4u
#define D12P_EBAR_MIP_COPY 2u
#define D12P_EBAR_MIP_COPY_SIZE 16u
/* aliased_discard 的放置缓冲字节数：与堆的放置对齐相同（64 KiB） */
#define D12P_EBAR_PLACED_BYTES 65536u

/* ---- 期望值 ----------------------------------------------------------------- */

/* buffer_uav_to_srv：第一个着色器写 i*3+1，第二个乘 2。
 * global_uav：先写 i*3+1，再在同一个 UAV 上加 1。 */
static UINT32
d12p_ebar_want_uav_to_srv(UINT64 i)
{
   return ((UINT32)i * 3u + 1u) * 2u;
}

static UINT32
d12p_ebar_want_global(UINT64 i)
{
   return (UINT32)i * 3u + 2u;
}

/* texture_rt_to_srv：第 i 个元素取列 i % 64、行 i / 64，着色器写 列*100+行 */
static UINT32
d12p_ebar_want_tex(UINT64 i)
{
   return (UINT32)(i % D12P_EBAR_TEX_SIZE) * 100u + (UINT32)(i / D12P_EBAR_TEX_SIZE);
}

/* ebar_const_ps 的常量颜色（0.25、0.5、0.75、1）在 R8G8B8A8_UNORM 上的字节值，按同一份
 * 输入在 C 里算：先乘 255 再加 0.5，取整。 */
static void
d12p_ebar_const_rgba(unsigned char rgba[4])
{
   rgba[0] = (unsigned char)(0.25f * 255.0f + 0.5f);
   rgba[1] = (unsigned char)(0.5f * 255.0f + 0.5f);
   rgba[2] = (unsigned char)(0.75f * 255.0f + 0.5f);
   rgba[3] = (unsigned char)(1.0f * 255.0f + 0.5f);
}

/* subresource_range 的上传图案：mip 2 的列 x、行 y、通道 c 的字节值 */
static unsigned char
d12p_ebar_mip_byte(unsigned x, unsigned y, unsigned c)
{
   return (unsigned char)(x * 3u + y * 7u + c * 11u + 5u);
}

/* ---- 着色器与结果行 --------------------------------------------------------- */

static const struct d12p_pso_dxil *
d12p_ebar_find(const char *name)
{
   for (unsigned i = 0; i < d12p_ebar_dxil_count; i++) {
      if (strcmp(d12p_ebar_dxil_table[i].name, name) == 0)
         return &d12p_ebar_dxil_table[i];
   }
   return NULL;
}

/* 一项的结果行。本组的判定行以 D12P-EBAR 开头（其它组的判定行是 TEST 行），计数仍用
 * g_pass、g_fail，main 末尾的 RESULT 行取这两个数。 */
static void
d12p_ebar_result(unsigned idx, const char *test, int pass, const char *detail)
{
   printf("D12P-EBAR a%u test=%s %s", idx, test, pass ? "PASS" : "FAIL");
   if (detail[0] != '\0')
      printf(" %s", detail);
   printf("\n");
   if (pass)
      g_pass++;
   else
      g_fail++;
}

/* 一项没有运行：一行 SKIP 与原因，不计数 */
static void
d12p_ebar_skip(unsigned idx, const char *detail)
{
   printf("D12P-EBAR a%u SKIP %s\n", idx, detail);
}

/* ---- 增强屏障 --------------------------------------------------------------- */

/* 缓冲屏障：两侧的同步与访问由调用方按测试的目的给出；区间取整块（Offset 0、
 * Size 为全 1，见规格的 D3D12_BUFFER_BARRIER 一节）。 */
static void
d12p_ebar_buffer_barrier(ID3D12GraphicsCommandList7 *cl, ID3D12Resource *res, D3D12_BARRIER_SYNC before_sync,
                         D3D12_BARRIER_ACCESS before_access, D3D12_BARRIER_SYNC after_sync,
                         D3D12_BARRIER_ACCESS after_access)
{
   D3D12_BUFFER_BARRIER barrier;
   D3D12_BARRIER_GROUP group;

   memset(&barrier, 0, sizeof(barrier));
   barrier.SyncBefore = before_sync;
   barrier.SyncAfter = after_sync;
   barrier.AccessBefore = before_access;
   barrier.AccessAfter = after_access;
   barrier.pResource = res;
   barrier.Offset = 0;
   barrier.Size = UINT64_MAX;
   memset(&group, 0, sizeof(group));
   group.Type = D3D12_BARRIER_TYPE_BUFFER;
   group.NumBarriers = 1;
   group.pBufferBarriers = &barrier;
   cl->lpVtbl->Barrier(cl, 1, &group);
}

/* 全局屏障：不带资源，只给同步与访问（同一个 UAV 上两次派发用它排序） */
static void
d12p_ebar_global_barrier(ID3D12GraphicsCommandList7 *cl, D3D12_BARRIER_SYNC before_sync,
                         D3D12_BARRIER_ACCESS before_access, D3D12_BARRIER_SYNC after_sync,
                         D3D12_BARRIER_ACCESS after_access)
{
   D3D12_GLOBAL_BARRIER barrier;
   D3D12_BARRIER_GROUP group;

   memset(&barrier, 0, sizeof(barrier));
   barrier.SyncBefore = before_sync;
   barrier.SyncAfter = after_sync;
   barrier.AccessBefore = before_access;
   barrier.AccessAfter = after_access;
   memset(&group, 0, sizeof(group));
   group.Type = D3D12_BARRIER_TYPE_GLOBAL;
   group.NumBarriers = 1;
   group.pGlobalBarriers = &barrier;
   cl->lpVtbl->Barrier(cl, 1, &group);
}

/* 纹理屏障。range 为空时子资源区间的六个字段都是 0：NumMipLevels 为 0 表示按子资源
 * 下标处理，下标 0 就是单 mip 单层纹理的唯一子资源。 */
static void
d12p_ebar_texture_barrier(ID3D12GraphicsCommandList7 *cl, ID3D12Resource *res,
                          const D3D12_BARRIER_SUBRESOURCE_RANGE *range, D3D12_BARRIER_SYNC before_sync,
                          D3D12_BARRIER_ACCESS before_access, D3D12_BARRIER_LAYOUT before_layout,
                          D3D12_BARRIER_SYNC after_sync, D3D12_BARRIER_ACCESS after_access,
                          D3D12_BARRIER_LAYOUT after_layout, D3D12_TEXTURE_BARRIER_FLAGS flags)
{
   D3D12_TEXTURE_BARRIER barrier;
   D3D12_BARRIER_GROUP group;

   memset(&barrier, 0, sizeof(barrier));
   barrier.SyncBefore = before_sync;
   barrier.SyncAfter = after_sync;
   barrier.AccessBefore = before_access;
   barrier.AccessAfter = after_access;
   barrier.LayoutBefore = before_layout;
   barrier.LayoutAfter = after_layout;
   barrier.pResource = res;
   if (range != NULL)
      barrier.Subresources = *range;
   barrier.Flags = flags;
   memset(&group, 0, sizeof(group));
   group.Type = D3D12_BARRIER_TYPE_TEXTURE;
   group.NumBarriers = 1;
   group.pTextureBarriers = &barrier;
   cl->lpVtbl->Barrier(cl, 1, &group);
}

/* ---- 资源与队列 ------------------------------------------------------------- */

/* 缓冲的资源描述（1 版）。初始布局只能是 UNDEFINED，见规格的 New Resource Creation
 * API's 一节。 */
static void
d12p_ebar_buffer_desc1(D3D12_RESOURCE_DESC1 *desc, UINT64 bytes, D3D12_RESOURCE_FLAGS flags)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc->Width = bytes;
   desc->Height = 1;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = 1;
   desc->Format = DXGI_FORMAT_UNKNOWN;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   desc->Flags = flags;
}

/* 单采样二维纹理的资源描述（1 版） */
static void
d12p_ebar_texture_desc1(D3D12_RESOURCE_DESC1 *desc, UINT64 width, UINT height, UINT16 mips, DXGI_FORMAT format,
                        D3D12_RESOURCE_FLAGS flags)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc->Width = width;
   desc->Height = height;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = mips;
   desc->Format = format;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc->Flags = flags;
}

/* 提交资源：用带初始布局的创建接口（ID3D12Device10::CreateCommittedResource3）。
 * 缓冲的布局只能是 UNDEFINED；纹理用调用方给的初始布局。 */
static HRESULT
d12p_ebar_committed(ID3D12Device10 *dev10, D3D12_HEAP_TYPE type, const D3D12_RESOURCE_DESC1 *desc,
                    D3D12_BARRIER_LAYOUT layout, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;

   memset(&props, 0, sizeof(props));
   props.Type = type;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   *out = NULL;
   return dev10->lpVtbl->CreateCommittedResource3(dev10, &props, D3D12_HEAP_FLAG_NONE, desc, layout, NULL, NULL, 0,
                                                 NULL, &IID_ID3D12Resource, (void **)out);
}

/* 堆上的放置资源（ID3D12Device10::CreatePlacedResource2）。缓冲的布局只能是 UNDEFINED；
 * 纹理给 UNDEFINED 时随后可以用带 DISCARD 的屏障激活。 */
static HRESULT
d12p_ebar_placed(ID3D12Device10 *dev10, ID3D12Heap *heap, UINT64 offset, const D3D12_RESOURCE_DESC1 *desc,
                 D3D12_BARRIER_LAYOUT layout, ID3D12Resource **out)
{
   *out = NULL;
   return dev10->lpVtbl->CreatePlacedResource2(dev10, heap, offset, desc, layout, NULL, 0, NULL,
                                              &IID_ID3D12Resource, (void **)out);
}

/* 上传堆缓冲：建出后映射，把 data 的 bytes 字节写进去，再解除映射 */
static HRESULT
d12p_ebar_upload(ID3D12Device10 *dev10, const void *data, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_RESOURCE_DESC1 desc;
   D3D12_RANGE range = { 0, 0 }; /* 只写：CPU 不会读 */
   void *p = NULL;
   HRESULT hr;

   d12p_ebar_buffer_desc1(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_ebar_committed(dev10, D3D12_HEAP_TYPE_UPLOAD, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED, out);
   if (FAILED(hr) || *out == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = (*out)->lpVtbl->Map(*out, 0, &range, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(p, data, (size_t)bytes);
   (*out)->lpVtbl->Unmap(*out, 0, NULL);
   return S_OK;
}

/* 回读堆缓冲 */
static HRESULT
d12p_ebar_readback(ID3D12Device10 *dev10, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_RESOURCE_DESC1 desc;

   d12p_ebar_buffer_desc1(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);
   return d12p_ebar_committed(dev10, D3D12_HEAP_TYPE_READBACK, &desc, D3D12_BARRIER_LAYOUT_UNDEFINED, out);
}

/* 一次测试的队列、分配器、列表、列表的 7 版接口与设备的 10 版接口。stage 写出失败
 * 发生的一步。 */
typedef struct D12P_EBAR_PASS {
   D12P_COMPUTE_PASS pass;
   ID3D12GraphicsCommandList *list;
   ID3D12GraphicsCommandList7 *list7;
   ID3D12Device10 *dev10;
} D12P_EBAR_PASS;

static HRESULT
d12p_ebar_pass_create(ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type, D12P_EBAR_PASS *p, const char **stage)
{
   HRESULT hr;

   memset(p, 0, sizeof(*p));
   *stage = "queue";
   hr = d12p_compute_pass_create(dev, type, &p->pass);
   if (FAILED(hr) || p->pass.list == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   p->list = p->pass.list;
   *stage = "list7";
   hr = p->list->lpVtbl->QueryInterface(p->list, &IID_ID3D12GraphicsCommandList7, (void **)&p->list7);
   if (FAILED(hr) || p->list7 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "device10";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device10, (void **)&p->dev10);
   if (FAILED(hr) || p->dev10 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "ok";
   return S_OK;
}

static void
d12p_ebar_pass_destroy(D12P_EBAR_PASS *p)
{
   if (p->list7 != NULL)
      p->list7->lpVtbl->Release(p->list7);
   if (p->dev10 != NULL)
      p->dev10->lpVtbl->Release(p->dev10);
   d12p_compute_pass_destroy(&p->pass);
   memset(p, 0, sizeof(*p));
}

/* 关闭、执行、等待。失败时把原因写进 why 并返回 0；成功返回 1。 */
static int
d12p_ebar_execute(unsigned idx, const char *test, ID3D12Device *dev, D12P_EBAR_PASS *p, const char *stage,
                  char *why, size_t whysz)
{
   D12P_CMD_RUN run;
   const HRESULT close_hr = p->list->lpVtbl->Close(p->list);
   HRESULT removed;

   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, p->pass.queue, p->list, &run);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-EBAR a%u test=%s stage=%s close_hr=0x%08lx fence_hr=0x%08lx wait=%lu removed=0x%08lx\n", idx,
          test, stage, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)removed);
   if (FAILED(close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &run);
      return 0;
   }
   if (removed != S_OK) {
      snprintf(why, whysz, "device_removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* 映射回读缓冲的前 bytes 字节。*out 为 NULL 表示映射失败。 */
static HRESULT
d12p_ebar_map(ID3D12Resource *rb, SIZE_T bytes, void **out)
{
   D3D12_RANGE all;

   all.Begin = 0;
   all.End = bytes;
   *out = NULL;
   return rb->lpVtbl->Map(rb, 0, &all, out);
}

/* 映射回读缓冲，按 want 逐元素比对 count 个 32 位无符号数。diff 写不符的个数，第一个
 * 不符的下标、实际值与期望值写进 first、got、expected。 */
static HRESULT
d12p_ebar_read_dwords(ID3D12Resource *rb, UINT64 offset, UINT64 count, UINT32 (*want)(UINT64), UINT64 *diff,
                      UINT64 *first, UINT32 *got, UINT32 *expected)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   const UINT64 base = offset / 4u;
   void *p = NULL;
   HRESULT hr;

   *diff = count;
   *first = 0;
   *got = 0;
   *expected = 0;
   all.Begin = 0;
   all.End = (SIZE_T)(offset + count * 4u);
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *diff = 0;
   for (UINT64 i = 0; i < count; i++) {
      const UINT32 g = ((const UINT32 *)p)[base + i];
      const UINT32 w = want(i);

      if (g != w) {
         if (*diff == 0) {
            *first = i;
            *got = g;
            *expected = w;
         }
         (*diff)++;
      }
   }
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* 一份计算管线状态：1.1 版根签名，每个单范围描述符表各占一个根参数（与 -compute 的
 * 描述符表写法相同）。stage 写出失败发生的一步。 */
static HRESULT
d12p_ebar_cs_open(ID3D12Device *dev, const char *shader, const struct d12p_pso_span *spans, unsigned nspans,
                  ID3D12RootSignature **rs, ID3D12PipelineState **pso, const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_ebar_find(shader);
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (nspans < 1u || nspans > 2u || !d12p_pso_container_ok(sh))
      return E_FAIL;
   d12p_pso_fill_tables(ranges, params, nspans, spans, &ver);
   *stage = "rs";
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, sh, pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return hr;
}

/* 一份图形管线状态：没有输入布局（顶点着色器只按 SV_VertexID 取顶点），三角列表，
 * 剔除关、深度关，一个渲染目标（格式由调用方给）。 */
static HRESULT
d12p_ebar_gfx_pso(ID3D12Device *dev, ID3D12RootSignature *rs, DXGI_FORMAT rt_format,
                  const struct d12p_pso_dxil *vs, const struct d12p_pso_dxil *ps, ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   desc.DepthStencilState.DepthEnable = FALSE;
   desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.SampleMask = 0xFFFFFFFFu;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = rt_format;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.SampleDesc.Quality = 0;
   desc.NodeMask = 0;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 一份渲染目标的 RTV 堆与视图 */
static HRESULT
d12p_ebar_rtv(ID3D12Device *dev, ID3D12Resource *tex, ID3D12DescriptorHeap **heap,
              D3D12_CPU_DESCRIPTOR_HANDLE *rtv)
{
   HRESULT hr;
   UINT inc;

   *heap = NULL;
   memset(rtv, 0, sizeof(*rtv));
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, heap);
   if (FAILED(hr) || *heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   *rtv = d12p_tex_desc_slot(*heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, tex, NULL, *rtv);
   return S_OK;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* buffer_uav_to_srv：写 UAV、UAV → SRV 的缓冲屏障、读 SRV 写第二个 UAV、
 * 第二个 UAV → COPY_SOURCE、拷贝回读比对。 */
static void
d12p_ebar_buffer_uav_to_srv(unsigned idx, ID3D12Device *dev)
{
   static const struct d12p_pso_span spans[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   const UINT64 bytes = (UINT64)D12P_EBAR_UAV_COUNT * 4u;
   D12P_EBAR_PASS pass;
   D3D12_RESOURCE_DESC1 bdesc;
   ID3D12Resource *uav_src = NULL, *uav_dst = NULL, *rb = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso_write = NULL, *pso_read = NULL;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu_srv, gpu_src, gpu_dst;
   UINT inc = 0;
   UINT64 diff = 0u, first = 0u;
   UINT32 got = 0u, want_first = 0u;
   const char *stage = "";
   char why[224] = "";
   char tail[112] = "";
   HRESULT pass_hr, buf_hr = E_FAIL, heap_hr = E_FAIL, rs_hr = E_FAIL, pso_read_hr = E_FAIL;
   HRESULT read_hr = E_FAIL;
   int ok = 1;

   memset(&gpu_srv, 0, sizeof(gpu_srv));
   memset(&gpu_src, 0, sizeof(gpu_src));
   memset(&gpu_dst, 0, sizeof(gpu_dst));
   pass_hr = d12p_ebar_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass, &stage);
   if (SUCCEEDED(pass_hr)) {
      d12p_ebar_buffer_desc1(&bdesc, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
      buf_hr = d12p_ebar_committed(pass.dev10, D3D12_HEAP_TYPE_DEFAULT, &bdesc, D3D12_BARRIER_LAYOUT_UNDEFINED,
                                   &uav_src);
      if (SUCCEEDED(buf_hr) && uav_src != NULL)
         buf_hr = d12p_ebar_committed(pass.dev10, D3D12_HEAP_TYPE_DEFAULT, &bdesc,
                                      D3D12_BARRIER_LAYOUT_UNDEFINED, &uav_dst);
      if (SUCCEEDED(buf_hr) && uav_dst != NULL)
         buf_hr = d12p_ebar_readback(pass.dev10, bytes, &rb);
      if (SUCCEEDED(buf_hr) && (uav_src == NULL || uav_dst == NULL || rb == NULL))
         buf_hr = E_FAIL;
   }
   if (SUCCEEDED(buf_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 3,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         d12p_compute_srv(dev, uav_src, DXGI_FORMAT_R32_UINT, 0u, D12P_EBAR_UAV_COUNT, 0u,
                          d12p_tex_desc_slot(heap, 0, inc));
         d12p_compute_uav(dev, uav_src, NULL, DXGI_FORMAT_R32_UINT, 0u, D12P_EBAR_UAV_COUNT, 0u, 0u,
                          d12p_tex_desc_slot(heap, 1, inc));
         d12p_compute_uav(dev, uav_dst, NULL, DXGI_FORMAT_R32_UINT, 0u, D12P_EBAR_UAV_COUNT, 0u, 0u,
                          d12p_tex_desc_slot(heap, 2, inc));
         heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu_srv);
         gpu_src = gpu_srv;
         gpu_src.ptr += (UINT64)inc;
         gpu_dst = gpu_srv;
         gpu_dst.ptr += (UINT64)inc * 2u;
      } else if (SUCCEEDED(heap_hr)) {
         heap_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "rs";
      rs_hr = d12p_ebar_cs_open(dev, "ebar_write_uav", spans, 2u, &rs, &pso_write, &stage);
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      stage = "pso_read";
      pso_read_hr = d12p_pso_open_cs(dev, rs, d12p_ebar_find("ebar_read_uav_srv"), &pso_read);
      if (SUCCEEDED(pso_read_hr) && pso_read == NULL)
         pso_read_hr = E_FAIL;
   }
   printf("D12P-EBAR a%u test=buffer_uav_to_srv stage=setup pass_hr=0x%08lx buffer_hr=0x%08lx heap_hr=0x%08lx "
          "rs_hr=0x%08lx pso_read_hr=0x%08lx elements=%u bytes=%llu\n",
          idx, (unsigned long)pass_hr, (unsigned long)buf_hr, (unsigned long)heap_hr, (unsigned long)rs_hr,
          (unsigned long)pso_read_hr, D12P_EBAR_UAV_COUNT, (unsigned long long)bytes);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "pass stage=%s hr=0x%08lx", stage, (unsigned long)pass_hr);
   else if (FAILED(buf_hr))
      snprintf(why, sizeof(why), "buffer_hr=0x%08lx", (unsigned long)buf_hr);
   else if (FAILED(heap_hr))
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_read_hr))
      snprintf(why, sizeof(why), "pso_read stage=%s hr=0x%08lx", stage, (unsigned long)pso_read_hr);
   if (why[0] != '\0')
      ok = 0;

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso_write);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, gpu_src);
      cl->lpVtbl->Dispatch(cl, D12P_EBAR_UAV_COUNT / 64u, 1, 1);
      d12p_ebar_buffer_barrier(pass.list7, uav_src, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_SHADER_RESOURCE);
      cl->lpVtbl->SetPipelineState(cl, pso_read);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, gpu_srv);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, gpu_dst);
      cl->lpVtbl->Dispatch(cl, D12P_EBAR_UAV_COUNT / 64u, 1, 1);
      d12p_ebar_buffer_barrier(pass.list7, uav_dst, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_COPY,
                               D3D12_BARRIER_ACCESS_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, uav_dst, 0, bytes);
      ok = d12p_ebar_execute(idx, "buffer_uav_to_srv", dev, &pass, "run", why, sizeof(why));
      if (ok) {
         read_hr = d12p_ebar_read_dwords(rb, 0, D12P_EBAR_UAV_COUNT, d12p_ebar_want_uav_to_srv, &diff, &first,
                                         &got, &want_first);
         printf("D12P-EBAR a%u test=buffer_uav_to_srv stage=read read_hr=0x%08lx diff=%llu first_bad=%llu "
                "got=%lu want=%lu\n",
                idx, (unsigned long)read_hr, (unsigned long long)diff, (unsigned long long)first,
                (unsigned long)got, (unsigned long)want_first);
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (diff != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "first_bad=%llu got=%lu want=%lu diff=%llu", (unsigned long long)first,
                     (unsigned long)got, (unsigned long)want_first, (unsigned long long)diff);
         }
      }
   }

   if (ok) {
      snprintf(tail, sizeof(tail), "elements=%u", D12P_EBAR_UAV_COUNT);
      d12p_ebar_result(idx, "buffer_uav_to_srv", 1, tail);
   } else {
      d12p_ebar_result(idx, "buffer_uav_to_srv", 0, why[0] != '\0' ? why : "setup failed");
   }

   d12p_ebar_pass_destroy(&pass);
   if (pso_read != NULL)
      pso_read->lpVtbl->Release(pso_read);
   if (pso_write != NULL)
      pso_write->lpVtbl->Release(pso_write);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (uav_dst != NULL)
      uav_dst->lpVtbl->Release(uav_dst);
   if (uav_src != NULL)
      uav_src->lpVtbl->Release(uav_src);
}

/* global_uav：同一个 UAV 上两次派发，中间一个全局屏障（两侧都是
 * COMPUTE_SHADING/UNORDERED_ACCESS）。第一次写 i*3+1，第二次加 1。 */
static void
d12p_ebar_global_uav(unsigned idx, ID3D12Device *dev)
{
   static const struct d12p_pso_span spans[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   const UINT64 bytes = (UINT64)D12P_EBAR_UAV_COUNT * 4u;
   D12P_EBAR_PASS pass;
   D3D12_RESOURCE_DESC1 bdesc;
   ID3D12Resource *uav = NULL, *rb = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso_write = NULL, *pso_add = NULL;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   UINT64 diff = 0u, first = 0u;
   UINT32 got = 0u, want_first = 0u;
   const char *stage = "";
   char why[224] = "";
   char tail[112] = "";
   HRESULT pass_hr, buf_hr = E_FAIL, heap_hr = E_FAIL, rs_hr = E_FAIL, pso_add_hr = E_FAIL;
   HRESULT read_hr = E_FAIL;
   int ok = 1;

   memset(&gpu, 0, sizeof(gpu));
   pass_hr = d12p_ebar_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass, &stage);
   if (SUCCEEDED(pass_hr)) {
      d12p_ebar_buffer_desc1(&bdesc, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
      buf_hr = d12p_ebar_committed(pass.dev10, D3D12_HEAP_TYPE_DEFAULT, &bdesc, D3D12_BARRIER_LAYOUT_UNDEFINED, &uav);
      if (SUCCEEDED(buf_hr) && uav != NULL)
         buf_hr = d12p_ebar_readback(pass.dev10, bytes, &rb);
      if (SUCCEEDED(buf_hr) && (uav == NULL || rb == NULL))
         buf_hr = E_FAIL;
   }
   if (SUCCEEDED(buf_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

         d12p_compute_uav(dev, uav, NULL, DXGI_FORMAT_R32_UINT, 0u, D12P_EBAR_UAV_COUNT, 0u, 0u,
                          d12p_tex_desc_slot(heap, 0, inc));
         heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
      } else if (SUCCEEDED(heap_hr)) {
         heap_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "rs";
      rs_hr = d12p_ebar_cs_open(dev, "ebar_write_uav", spans, 1u, &rs, &pso_write, &stage);
   }
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      stage = "pso_add";
      pso_add_hr = d12p_pso_open_cs(dev, rs, d12p_ebar_find("ebar_add_uav"), &pso_add);
      if (SUCCEEDED(pso_add_hr) && pso_add == NULL)
         pso_add_hr = E_FAIL;
   }
   printf("D12P-EBAR a%u test=global_uav stage=setup pass_hr=0x%08lx buffer_hr=0x%08lx heap_hr=0x%08lx "
          "rs_hr=0x%08lx pso_add_hr=0x%08lx elements=%u\n",
          idx, (unsigned long)pass_hr, (unsigned long)buf_hr, (unsigned long)heap_hr, (unsigned long)rs_hr,
          (unsigned long)pso_add_hr, D12P_EBAR_UAV_COUNT);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "pass stage=%s hr=0x%08lx", stage, (unsigned long)pass_hr);
   else if (FAILED(buf_hr))
      snprintf(why, sizeof(why), "buffer_hr=0x%08lx", (unsigned long)buf_hr);
   else if (FAILED(heap_hr))
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_add_hr))
      snprintf(why, sizeof(why), "pso_add stage=%s hr=0x%08lx", stage, (unsigned long)pso_add_hr);
   if (why[0] != '\0')
      ok = 0;

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso_write);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, gpu);
      cl->lpVtbl->Dispatch(cl, D12P_EBAR_UAV_COUNT / 64u, 1, 1);
      d12p_ebar_global_barrier(pass.list7, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS);
      cl->lpVtbl->SetPipelineState(cl, pso_add);
      cl->lpVtbl->Dispatch(cl, D12P_EBAR_UAV_COUNT / 64u, 1, 1);
      d12p_ebar_buffer_barrier(pass.list7, uav, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_COPY,
                               D3D12_BARRIER_ACCESS_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, uav, 0, bytes);
      ok = d12p_ebar_execute(idx, "global_uav", dev, &pass, "run", why, sizeof(why));
      if (ok) {
         read_hr = d12p_ebar_read_dwords(rb, 0, D12P_EBAR_UAV_COUNT, d12p_ebar_want_global, &diff, &first, &got,
                                         &want_first);
         printf("D12P-EBAR a%u test=global_uav stage=read read_hr=0x%08lx diff=%llu first_bad=%llu got=%lu "
                "want=%lu\n",
                idx, (unsigned long)read_hr, (unsigned long long)diff, (unsigned long long)first,
                (unsigned long)got, (unsigned long)want_first);
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (diff != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "first_bad=%llu got=%lu want=%lu diff=%llu", (unsigned long long)first,
                     (unsigned long)got, (unsigned long)want_first, (unsigned long long)diff);
         }
      }
   }

   if (ok) {
      snprintf(tail, sizeof(tail), "elements=%u dispatch=2", D12P_EBAR_UAV_COUNT);
      d12p_ebar_result(idx, "global_uav", 1, tail);
   } else {
      d12p_ebar_result(idx, "global_uav", 0, why[0] != '\0' ? why : "setup failed");
   }

   d12p_ebar_pass_destroy(&pass);
   if (pso_add != NULL)
      pso_add->lpVtbl->Release(pso_add);
   if (pso_write != NULL)
      pso_write->lpVtbl->Release(pso_write);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
}

/* texture_rt_to_srv：画一张按像素坐标着色的 64×64 渲染目标，纹理屏障
 * RENDER_TARGET → SHADER_RESOURCE，计算着色器 Load 之后写 UAV 缓冲，回读比对。 */
static void
d12p_ebar_texture_rt_to_srv(unsigned idx, ID3D12Device *dev)
{
   static const struct d12p_pso_span spans[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   const UINT64 bytes = (UINT64)D12P_EBAR_TEX_PIXELS * 4u;
   D12P_EBAR_PASS pass;
   D3D12_RESOURCE_DESC1 tdesc, bdesc;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   ID3D12Resource *tex = NULL, *uav = NULL, *rb = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL, *vis_heap = NULL;
   ID3D12RootSignature *rs_gfx = NULL, *rs_cs = NULL;
   ID3D12PipelineState *pso_gfx = NULL, *pso_cs = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu_srv, gpu_uav;
   const struct d12p_pso_dxil *vs = d12p_ebar_find("ebar_quad_vs");
   const struct d12p_pso_dxil *ps = d12p_ebar_find("ebar_xy_ps");
   UINT64 diff = 0u, first = 0u;
   UINT32 got = 0u, want_first = 0u;
   const char *stage = "";
   char why[224] = "";
   char tail[112] = "";
   HRESULT pass_hr, tex_hr = E_FAIL, rtv_hr = E_FAIL, gfx_rs_hr = E_FAIL, pso_hr = E_FAIL;
   HRESULT uav_hr = E_FAIL, rb_hr = E_FAIL, heap_hr = E_FAIL, rs_hr = E_FAIL;
   HRESULT read_hr = E_FAIL;
   int shaders_ok, ok = 1;

   memset(&rtv, 0, sizeof(rtv));
   memset(&gpu_srv, 0, sizeof(gpu_srv));
   memset(&gpu_uav, 0, sizeof(gpu_uav));
   memset(&srv, 0, sizeof(srv));
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) &&
                d12p_pso_container_ok(d12p_ebar_find("ebar_tex_load"));
   pass_hr = d12p_ebar_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass, &stage);
   if (SUCCEEDED(pass_hr)) {
      stage = "tex";
      d12p_ebar_texture_desc1(&tdesc, D12P_EBAR_TEX_SIZE, D12P_EBAR_TEX_SIZE, 1, DXGI_FORMAT_R32G32_UINT,
                              D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      tex_hr = d12p_ebar_committed(pass.dev10, D3D12_HEAP_TYPE_DEFAULT, &tdesc, D3D12_BARRIER_LAYOUT_RENDER_TARGET,
                                   &tex);
      if (SUCCEEDED(tex_hr) && tex != NULL)
         rtv_hr = d12p_ebar_rtv(dev, tex, &rtv_heap, &rtv);
      else if (SUCCEEDED(tex_hr))
         tex_hr = E_FAIL;
      if (SUCCEEDED(rtv_hr)) {
         d12p_pso_fill_empty(&ver);
         stage = "gfx_rs";
         gfx_rs_hr = d12p_pso_open_rs(dev, &ver, &rs_gfx, &stage);
      }
      if (SUCCEEDED(gfx_rs_hr) && rs_gfx != NULL && shaders_ok) {
         stage = "pso_gfx";
         pso_hr = d12p_ebar_gfx_pso(dev, rs_gfx, DXGI_FORMAT_R32G32_UINT, vs, ps, &pso_gfx);
         if (SUCCEEDED(pso_hr) && pso_gfx == NULL)
            pso_hr = E_FAIL;
      }
      if (SUCCEEDED(pso_hr)) {
         d12p_ebar_buffer_desc1(&bdesc, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
         stage = "uav";
         uav_hr = d12p_ebar_committed(pass.dev10, D3D12_HEAP_TYPE_DEFAULT, &bdesc,
                                      D3D12_BARRIER_LAYOUT_UNDEFINED, &uav);
         if (SUCCEEDED(uav_hr) && uav != NULL)
            rb_hr = d12p_ebar_readback(pass.dev10, bytes, &rb);
         if (SUCCEEDED(rb_hr) && (uav == NULL || rb == NULL))
            rb_hr = E_FAIL;
      }
      if (SUCCEEDED(rb_hr)) {
         stage = "heap";
         heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2,
                                      D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vis_heap);
         if (SUCCEEDED(heap_hr) && vis_heap != NULL) {
            const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                           D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            srv.Format = DXGI_FORMAT_R32G32_UINT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MostDetailedMip = 0;
            srv.Texture2D.MipLevels = 1;
            dev->lpVtbl->CreateShaderResourceView(dev, tex, &srv, d12p_tex_desc_slot(vis_heap, 0, inc));
            d12p_compute_uav(dev, uav, NULL, DXGI_FORMAT_R32_UINT, 0u, D12P_EBAR_TEX_PIXELS, 0u, 0u,
                             d12p_tex_desc_slot(vis_heap, 1, inc));
            vis_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(vis_heap, &gpu_srv);
            gpu_uav = gpu_srv;
            gpu_uav.ptr += (UINT64)inc;
         } else if (SUCCEEDED(heap_hr)) {
            heap_hr = E_FAIL;
         }
      }
      if (SUCCEEDED(heap_hr)) {
         stage = "rs";
         rs_hr = d12p_ebar_cs_open(dev, "ebar_tex_load", spans, 2u, &rs_cs, &pso_cs, &stage);
      }
   }
   printf("D12P-EBAR a%u test=texture_rt_to_srv stage=setup pass_hr=0x%08lx shaders_ok=%d tex_hr=0x%08lx "
          "rtv_hr=0x%08lx gfx_rs_hr=0x%08lx pso_hr=0x%08lx uav_hr=0x%08lx rb_hr=0x%08lx heap_hr=0x%08lx "
          "rs_hr=0x%08lx pixels=%u\n",
          idx, (unsigned long)pass_hr, shaders_ok, (unsigned long)tex_hr, (unsigned long)rtv_hr,
          (unsigned long)gfx_rs_hr, (unsigned long)pso_hr, (unsigned long)uav_hr, (unsigned long)rb_hr,
          (unsigned long)heap_hr, (unsigned long)rs_hr, D12P_EBAR_TEX_PIXELS);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "pass stage=%s hr=0x%08lx", stage, (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "shader=ebar_quad_vs,ebar_xy_ps,ebar_tex_load container missing");
   else if (FAILED(tex_hr))
      snprintf(why, sizeof(why), "tex_hr=0x%08lx", (unsigned long)tex_hr);
   else if (FAILED(rtv_hr))
      snprintf(why, sizeof(why), "rtv_hr=0x%08lx", (unsigned long)rtv_hr);
   else if (FAILED(gfx_rs_hr))
      snprintf(why, sizeof(why), "gfx_rs stage=%s hr=0x%08lx", stage, (unsigned long)gfx_rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "pso stage=%s hr=0x%08lx", stage, (unsigned long)pso_hr);
   else if (FAILED(uav_hr))
      snprintf(why, sizeof(why), "uav_hr=0x%08lx", (unsigned long)uav_hr);
   else if (FAILED(rb_hr))
      snprintf(why, sizeof(why), "readback_hr=0x%08lx", (unsigned long)rb_hr);
   else if (FAILED(heap_hr))
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   if (why[0] != '\0')
      ok = 0;

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_EBAR_TEX_SIZE, (float)D12P_EBAR_TEX_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_EBAR_TEX_SIZE, (LONG)D12P_EBAR_TEX_SIZE);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs_gfx);
      cl->lpVtbl->SetPipelineState(cl, pso_gfx);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
      d12p_ebar_texture_barrier(pass.list7, tex, NULL, D3D12_BARRIER_SYNC_RENDER_TARGET,
                                D3D12_BARRIER_ACCESS_RENDER_TARGET, D3D12_BARRIER_LAYOUT_RENDER_TARGET,
                                D3D12_BARRIER_SYNC_COMPUTE_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                                D3D12_BARRIER_LAYOUT_SHADER_RESOURCE, D3D12_TEXTURE_BARRIER_FLAG_NONE);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &vis_heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs_cs);
      cl->lpVtbl->SetPipelineState(cl, pso_cs);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, gpu_srv);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, gpu_uav);
      cl->lpVtbl->Dispatch(cl, D12P_EBAR_TEX_SIZE / 8u, D12P_EBAR_TEX_SIZE / 8u, 1);
      d12p_ebar_buffer_barrier(pass.list7, uav, D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS, D3D12_BARRIER_SYNC_COPY,
                               D3D12_BARRIER_ACCESS_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, uav, 0, bytes);
      ok = d12p_ebar_execute(idx, "texture_rt_to_srv", dev, &pass, "run", why, sizeof(why));
      if (ok) {
         read_hr = d12p_ebar_read_dwords(rb, 0, D12P_EBAR_TEX_PIXELS, d12p_ebar_want_tex, &diff, &first, &got,
                                         &want_first);
         printf("D12P-EBAR a%u test=texture_rt_to_srv stage=read read_hr=0x%08lx diff=%llu first_bad=%llu "
                "got=%lu want=%lu\n",
                idx, (unsigned long)read_hr, (unsigned long long)diff, (unsigned long long)first,
                (unsigned long)got, (unsigned long)want_first);
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (diff != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "first_bad=%llu(x=%u,y=%u) got=%lu want=%lu diff=%llu",
                     (unsigned long long)first, (unsigned)(first % D12P_EBAR_TEX_SIZE),
                     (unsigned)(first / D12P_EBAR_TEX_SIZE), (unsigned long)got, (unsigned long)want_first,
                     (unsigned long long)diff);
         }
      }
   }

   if (ok) {
      snprintf(tail, sizeof(tail), "pixels=%u elements=%u", D12P_EBAR_TEX_PIXELS, D12P_EBAR_TEX_PIXELS);
      d12p_ebar_result(idx, "texture_rt_to_srv", 1, tail);
   } else {
      d12p_ebar_result(idx, "texture_rt_to_srv", 0, why[0] != '\0' ? why : "setup failed");
   }

   d12p_ebar_pass_destroy(&pass);
   if (pso_cs != NULL)
      pso_cs->lpVtbl->Release(pso_cs);
   if (rs_cs != NULL)
      rs_cs->lpVtbl->Release(rs_cs);
   if (vis_heap != NULL)
      vis_heap->lpVtbl->Release(vis_heap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   if (pso_gfx != NULL)
      pso_gfx->lpVtbl->Release(pso_gfx);
   if (rs_gfx != NULL)
      rs_gfx->lpVtbl->Release(rs_gfx);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* subresource_range：4 级 mip 的纹理建在 COPY_DEST 布局，只拷进 mip 2，纹理屏障只对
 * mip 2 的 {2, 1, 0, 1, 0, 1} 做 COPY_DEST → COPY_SOURCE，再拷回逐字节比对。 */
static void
d12p_ebar_subresource_range(unsigned idx, ID3D12Device *dev)
{
   D12P_EBAR_PASS pass;
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_DESC1 tdesc;
   D3D12_BARRIER_SUBRESOURCE_RANGE range;
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp, fp_rb;
   ID3D12Resource *tex = NULL, *up = NULL, *rb = NULL;
   UINT rows = 0;
   UINT64 total = 0;
   unsigned char *data = NULL;
   void *p = NULL;
   const char *stage = "";
   char why[224] = "";
   char tail[128] = "";
   HRESULT pass_hr, tex_hr = E_FAIL, up_hr = E_FAIL, rb_hr = E_FAIL, read_hr = E_FAIL;
   unsigned mismatch = 0, judged = 0;
   unsigned bad_x = 0, bad_y = 0, bad_c = 0, bad_got = 0, bad_want = 0;
   int ok = 1;

   memset(&fp, 0, sizeof(fp));
   memset(&fp_rb, 0, sizeof(fp_rb));
   pass_hr = d12p_ebar_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass, &stage);
   if (SUCCEEDED(pass_hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_EBAR_TEX_SIZE, D12P_EBAR_TEX_SIZE, 1,
                            D12P_EBAR_MIP_COUNT, DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
      d12p_ebar_texture_desc1(&tdesc, D12P_EBAR_TEX_SIZE, D12P_EBAR_TEX_SIZE, D12P_EBAR_MIP_COUNT,
                              DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE);
      stage = "tex";
      tex_hr = d12p_ebar_committed(pass.dev10, D3D12_HEAP_TYPE_DEFAULT, &tdesc, D3D12_BARRIER_LAYOUT_COPY_DEST,
                                   &tex);
      if (SUCCEEDED(tex_hr) && tex != NULL) {
         stage = "footprint";
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, D12P_EBAR_MIP_COPY, 1, 0, &fp, &rows, NULL, &total);
         if (total == 0 || rows == 0)
            tex_hr = E_FAIL;
      } else if (SUCCEEDED(tex_hr)) {
         tex_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(tex_hr)) {
      /* 上传图案：只填 mip 2 的 rows 行、每行 16 个像素、每像素 4 字节 */
      data = (unsigned char *)malloc((size_t)total);
      if (data == NULL) {
         tex_hr = E_OUTOFMEMORY;
      } else {
         memset(data, 0, (size_t)total);
         for (unsigned y = 0; y < rows && y < D12P_EBAR_MIP_COPY_SIZE; y++) {
            for (unsigned x = 0; x < D12P_EBAR_MIP_COPY_SIZE; x++) {
               for (unsigned c = 0; c < 4u; c++) {
                  data[(SIZE_T)fp.Offset + (SIZE_T)y * fp.Footprint.RowPitch + (SIZE_T)x * 4u + c] =
                     d12p_ebar_mip_byte(x, y, c);
               }
            }
         }
         stage = "upload";
         up_hr = d12p_ebar_upload(pass.dev10, data, total, &up);
      }
      free(data);
      data = NULL;
      if (SUCCEEDED(up_hr) && up != NULL)
         rb_hr = d12p_ebar_readback(pass.dev10, total, &rb);
      if (SUCCEEDED(rb_hr) && (up == NULL || rb == NULL))
         rb_hr = E_FAIL;
   }
   printf("D12P-EBAR a%u test=subresource_range stage=setup pass_hr=0x%08lx tex_hr=0x%08lx up_hr=0x%08lx "
          "rb_hr=0x%08lx row_pitch=%u rows=%u total=%llu mip=%u range={%u,%u,%u,%u,%u,%u}\n",
          idx, (unsigned long)pass_hr, (unsigned long)tex_hr, (unsigned long)up_hr, (unsigned long)rb_hr,
          fp.Footprint.RowPitch, rows, (unsigned long long)total, D12P_EBAR_MIP_COPY, D12P_EBAR_MIP_COPY, 1u, 0u,
          1u, 0u, 1u);

   if (FAILED(pass_hr))
      snprintf(why, sizeof(why), "pass stage=%s hr=0x%08lx", stage, (unsigned long)pass_hr);
   else if (FAILED(tex_hr))
      snprintf(why, sizeof(why), "tex stage=%s hr=0x%08lx", stage, (unsigned long)tex_hr);
   else if (FAILED(up_hr))
      snprintf(why, sizeof(why), "upload_hr=0x%08lx", (unsigned long)up_hr);
   else if (FAILED(rb_hr))
      snprintf(why, sizeof(why), "readback_hr=0x%08lx", (unsigned long)rb_hr);
   if (why[0] != '\0')
      ok = 0;

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      memset(&src, 0, sizeof(src));
      src.pResource = up;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      memset(&dst, 0, sizeof(dst));
      dst.pResource = tex;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = D12P_EBAR_MIP_COPY;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      memset(&range, 0, sizeof(range));
      range.IndexOrFirstMipLevel = D12P_EBAR_MIP_COPY;
      range.NumMipLevels = 1;
      range.FirstArraySlice = 0;
      range.NumArraySlices = 1;
      range.FirstPlane = 0;
      range.NumPlanes = 1;
      d12p_ebar_texture_barrier(pass.list7, tex, &range, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST,
                                D3D12_BARRIER_LAYOUT_COPY_DEST, D3D12_BARRIER_SYNC_COPY,
                                D3D12_BARRIER_ACCESS_COPY_SOURCE, D3D12_BARRIER_LAYOUT_COPY_SOURCE,
                                D3D12_TEXTURE_BARRIER_FLAG_NONE);
      fp_rb = fp;
      fp_rb.Offset = 0;
      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp_rb;
      memset(&src, 0, sizeof(src));
      src.pResource = tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = D12P_EBAR_MIP_COPY;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      ok = d12p_ebar_execute(idx, "subresource_range", dev, &pass, "run", why, sizeof(why));
      if (ok) {
         read_hr = d12p_ebar_map(rb, (SIZE_T)total, &p);
         printf("D12P-EBAR a%u test=subresource_range stage=read read_hr=0x%08lx\n", idx,
                (unsigned long)read_hr);
         if (FAILED(read_hr) || p == NULL) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else {
            for (unsigned y = 0; y < rows && y < D12P_EBAR_MIP_COPY_SIZE; y++) {
               for (unsigned x = 0; x < D12P_EBAR_MIP_COPY_SIZE; x++) {
                  for (unsigned c = 0; c < 4u; c++) {
                     const unsigned char g =
                        ((const unsigned char *)p)[(SIZE_T)fp_rb.Offset + (SIZE_T)y * fp_rb.Footprint.RowPitch +
                                                   (SIZE_T)x * 4u + c];
                     const unsigned char w = d12p_ebar_mip_byte(x, y, c);

                     judged++;
                     if (g != w) {
                        mismatch++;
                        if (mismatch == 1) {
                           bad_x = x;
                           bad_y = y;
                           bad_c = c;
                           bad_got = g;
                           bad_want = w;
                        }
                     }
                  }
               }
            }
            rb->lpVtbl->Unmap(rb, 0, NULL);
            if (mismatch != 0) {
               ok = 0;
               snprintf(why, sizeof(why), "first_bad=x=%u y=%u channel=%u got=%u want=%u judged=%u mismatch=%u",
                        bad_x, bad_y, bad_c, bad_got, bad_want, judged, mismatch);
            }
         }
      }
   }

   if (ok) {
      snprintf(tail, sizeof(tail), "judged=%u mip=%u footprint=%llu", judged, D12P_EBAR_MIP_COPY,
               (unsigned long long)total);
      d12p_ebar_result(idx, "subresource_range", 1, tail);
   } else {
      d12p_ebar_result(idx, "subresource_range", 0, why[0] != '\0' ? why : "setup failed");
   }

   d12p_ebar_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* aliased_discard：资源堆层级 2 的堆上偏移 0 放一个 64 KiB 缓冲与一张 64×64 渲染目标
 * 纹理。先把上传缓冲的伪随机字节拷进放置缓冲，缓冲屏障把它转到 NONE/NO_ACCESS；纹理
 * 屏障从 UNDEFINED 到 RENDER_TARGET 并带 DISCARD；整幅画一个常量颜色；再转到
 * COPY_SOURCE 拷回比对全部像素。 */
static void
d12p_ebar_aliased_discard(unsigned idx, ID3D12Device *dev)
{
   D12P_EBAR_PASS pass;
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC tdesc_legacy;
   D3D12_RESOURCE_DESC1 bdesc, tdesc;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   D3D12_BARRIER_SUBRESOURCE_RANGE all;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *buf = NULL, *tex = NULL, *up = NULL, *rb = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   const struct d12p_pso_dxil *vs = d12p_ebar_find("ebar_quad_vs");
   const struct d12p_pso_dxil *ps = d12p_ebar_find("ebar_const_ps");
   unsigned char *pattern = NULL;
   unsigned char want_rgba[4];
   void *p = NULL;
   UINT rows = 0;
   UINT64 total = 0;
   unsigned tier = 0;
   unsigned judged = 0, mismatch = 0;
   unsigned bad_x = 0, bad_y = 0;
   unsigned char bad_got[4] = { 0, 0, 0, 0 };
   const char *stage = "";
   char why[224] = "";
   char tail[128] = "";
   HRESULT opts_hr, pass_hr, heap_hr = E_FAIL, buf_hr = E_FAIL, up_hr = E_FAIL, tex_hr = E_FAIL;
   HRESULT rtv_hr = E_FAIL, rb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, read_hr = E_FAIL;
   int tier_ok, shaders_ok, ok = 1, skipped = 0;

   memset(&info, 0, sizeof(info));
   memset(&hdesc, 0, sizeof(hdesc));
   memset(&fp, 0, sizeof(fp));
   memset(&rtv, 0, sizeof(rtv));
   memset(&all, 0, sizeof(all));
   d12p_ebar_const_rgba(want_rgba);
   shaders_ok = d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps);
   pass_hr = d12p_ebar_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass, &stage);

   memset(&opts, 0, sizeof(opts));
   opts_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   if (SUCCEEDED(opts_hr))
      tier = (unsigned)opts.ResourceHeapTier;
   tier_ok = SUCCEEDED(opts_hr) && tier >= 2u;

   if (tier_ok && SUCCEEDED(pass_hr)) {
      d12p_tex_texture_desc(&tdesc_legacy, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_EBAR_TEX_SIZE,
                            D12P_EBAR_TEX_SIZE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
                            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      dev->lpVtbl->GetResourceAllocationInfo(dev, &info, 0, 1, &tdesc_legacy);
      hdesc.SizeInBytes = D12P_EBAR_PLACED_BYTES;
      if (info.SizeInBytes > D12P_EBAR_PLACED_BYTES && info.SizeInBytes != 0xffffffffffffffffull)
         hdesc.SizeInBytes = d12p_tex_round_up(info.SizeInBytes);
      hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
      hdesc.Properties.CreationNodeMask = 1;
      hdesc.Properties.VisibleNodeMask = 1;
      hdesc.Alignment = 0;
      hdesc.Flags = D3D12_HEAP_FLAG_NONE;
      stage = "heap";
      heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_ebar_buffer_desc1(&bdesc, D12P_EBAR_PLACED_BYTES, D3D12_RESOURCE_FLAG_NONE);
         stage = "placed_buffer";
         buf_hr = d12p_ebar_placed(pass.dev10, heap, 0, &bdesc, D3D12_BARRIER_LAYOUT_UNDEFINED, &buf);
         if (SUCCEEDED(buf_hr) && buf == NULL)
            buf_hr = E_FAIL;
      } else if (SUCCEEDED(heap_hr)) {
         heap_hr = E_FAIL;
      }
      /* 伪随机字节：线性同余，取高 8 位。旧数据被当成纹理头部读时形状不成立。 */
      if (SUCCEEDED(buf_hr)) {
         pattern = (unsigned char *)malloc((size_t)D12P_EBAR_PLACED_BYTES);
         if (pattern == NULL) {
            buf_hr = E_OUTOFMEMORY;
         } else {
            UINT32 s = 0x12345678u;

            for (unsigned i = 0; i < D12P_EBAR_PLACED_BYTES; i++) {
               s = s * 1664525u + 1013904223u;
               pattern[i] = (unsigned char)(s >> 24);
            }
            stage = "upload";
            up_hr = d12p_ebar_upload(pass.dev10, pattern, D12P_EBAR_PLACED_BYTES, &up);
         }
         free(pattern);
         pattern = NULL;
      }
      if (SUCCEEDED(up_hr)) {
         if (up == NULL) {
            up_hr = E_FAIL;
         } else {
            d12p_ebar_texture_desc1(&tdesc, D12P_EBAR_TEX_SIZE, D12P_EBAR_TEX_SIZE, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            stage = "placed_tex";
            tex_hr = d12p_ebar_placed(pass.dev10, heap, 0, &tdesc, D3D12_BARRIER_LAYOUT_UNDEFINED, &tex);
            if (SUCCEEDED(tex_hr) && tex == NULL)
               tex_hr = E_FAIL;
         }
      }
      if (SUCCEEDED(tex_hr)) {
         dev->lpVtbl->GetCopyableFootprints(dev, &tdesc_legacy, 0, 1, 0, &fp, &rows, NULL, &total);
         if (total == 0 || rows == 0) {
            tex_hr = E_FAIL;
         } else {
            rtv_hr = d12p_ebar_rtv(dev, tex, &rtv_heap, &rtv);
            if (SUCCEEDED(rtv_hr))
               rb_hr = d12p_ebar_readback(pass.dev10, total, &rb);
            if (SUCCEEDED(rb_hr) && rb == NULL)
               rb_hr = E_FAIL;
         }
      }
      if (SUCCEEDED(rb_hr) && shaders_ok) {
         d12p_pso_fill_empty(&ver);
         stage = "rs";
         rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      }
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         stage = "pso";
         pso_hr = d12p_ebar_gfx_pso(dev, rs, DXGI_FORMAT_R8G8B8A8_UNORM, vs, ps, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf("D12P-EBAR a%u test=aliased_discard stage=setup heap_tier_hr=0x%08lx heap_tier=%u heap_bytes=%llu "
          "alloc=%llu heap_hr=0x%08lx buffer_hr=0x%08lx upload_hr=0x%08lx tex_hr=0x%08lx rtv_hr=0x%08lx "
          "rb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, (unsigned long)opts_hr, tier, (unsigned long long)hdesc.SizeInBytes,
          (unsigned long long)info.SizeInBytes, (unsigned long)heap_hr, (unsigned long)buf_hr,
          (unsigned long)up_hr, (unsigned long)tex_hr, (unsigned long)rtv_hr, (unsigned long)rb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, fp.Footprint.RowPitch, rows,
          (unsigned long long)total);

   if (!tier_ok) {
      /* 资源堆层级不是 2：缓冲与渲染目标纹理不能混放，不建堆，不计入 RESULT */
      char detail[128];

      snprintf(detail, sizeof(detail), "reason=%s heap_tier=%u heap_tier_hr=0x%08lx",
               FAILED(opts_hr) ? "heap_tier_hr" : "heap_tier1", tier, (unsigned long)opts_hr);
      d12p_ebar_skip(idx, detail);
      skipped = 1;
      ok = 0;
   } else {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "pass stage=%s hr=0x%08lx", stage, (unsigned long)pass_hr);
      else if (FAILED(heap_hr))
         snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
      else if (FAILED(buf_hr))
         snprintf(why, sizeof(why), "placed_buffer offset=0 hr=0x%08lx", (unsigned long)buf_hr);
      else if (FAILED(up_hr))
         snprintf(why, sizeof(why), "upload_hr=0x%08lx", (unsigned long)up_hr);
      else if (FAILED(tex_hr))
         snprintf(why, sizeof(why), "placed_tex offset=0 hr=0x%08lx", (unsigned long)tex_hr);
      else if (FAILED(rtv_hr))
         snprintf(why, sizeof(why), "rtv_hr=0x%08lx", (unsigned long)rtv_hr);
      else if (FAILED(rb_hr))
         snprintf(why, sizeof(why), "readback_hr=0x%08lx", (unsigned long)rb_hr);
      else if (!shaders_ok)
         snprintf(why, sizeof(why), "shader=ebar_quad_vs,ebar_const_ps container missing");
      else if (FAILED(rs_hr))
         snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
      else if (FAILED(pso_hr))
         snprintf(why, sizeof(why), "pso stage=%s hr=0x%08lx", stage, (unsigned long)pso_hr);
      if (why[0] != '\0')
         ok = 0;
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->CopyBufferRegion(cl, buf, 0, up, 0, D12P_EBAR_PLACED_BYTES);
      d12p_ebar_buffer_barrier(pass.list7, buf, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST,
                               D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS);
      all.IndexOrFirstMipLevel = 0xFFFFFFFFu; /* NumMipLevels 为 0：这个下标表示全部子资源 */
      d12p_ebar_texture_barrier(pass.list7, tex, &all, D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS,
                                D3D12_BARRIER_LAYOUT_UNDEFINED, D3D12_BARRIER_SYNC_RENDER_TARGET,
                                D3D12_BARRIER_ACCESS_RENDER_TARGET, D3D12_BARRIER_LAYOUT_RENDER_TARGET,
                                D3D12_TEXTURE_BARRIER_FLAG_DISCARD);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_EBAR_TEX_SIZE, (float)D12P_EBAR_TEX_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_EBAR_TEX_SIZE, (LONG)D12P_EBAR_TEX_SIZE);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
      d12p_ebar_texture_barrier(pass.list7, tex, NULL, D3D12_BARRIER_SYNC_RENDER_TARGET,
                                D3D12_BARRIER_ACCESS_RENDER_TARGET, D3D12_BARRIER_LAYOUT_RENDER_TARGET,
                                D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE,
                                D3D12_BARRIER_LAYOUT_COPY_SOURCE, D3D12_TEXTURE_BARRIER_FLAG_NONE);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp;
      memset(&src, 0, sizeof(src));
      src.pResource = tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = 0;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      ok = d12p_ebar_execute(idx, "aliased_discard", dev, &pass, "run", why, sizeof(why));
      if (ok) {
         read_hr = d12p_ebar_map(rb, (SIZE_T)total, &p);
         printf("D12P-EBAR a%u test=aliased_discard stage=read read_hr=0x%08lx\n", idx,
                (unsigned long)read_hr);
         if (FAILED(read_hr) || p == NULL) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else {
            for (unsigned y = 0; y < D12P_EBAR_TEX_SIZE; y++) {
               for (unsigned x = 0; x < D12P_EBAR_TEX_SIZE; x++) {
                  const unsigned char *g = (const unsigned char *)p + (SIZE_T)fp.Offset +
                                           (SIZE_T)y * fp.Footprint.RowPitch + (SIZE_T)x * 4u;

                  judged++;
                  for (unsigned c = 0; c < 4u; c++) {
                     const int d = (int)g[c] - (int)want_rgba[c];

                     if (d > 1 || d < -1) {
                        mismatch++;
                        if (mismatch == 1) {
                           bad_x = x;
                           bad_y = y;
                           memcpy(bad_got, g, 4);
                        }
                        break;
                     }
                  }
               }
            }
            rb->lpVtbl->Unmap(rb, 0, NULL);
            if (mismatch != 0) {
               ok = 0;
               snprintf(why, sizeof(why),
                        "first_bad=x=%u y=%u got=%u,%u,%u,%u want=%u,%u,%u,%u judged=%u mismatch=%u", bad_x,
                        bad_y, bad_got[0], bad_got[1], bad_got[2], bad_got[3], want_rgba[0], want_rgba[1],
                        want_rgba[2], want_rgba[3], judged, mismatch);
            }
         }
      }
   }

   if (!skipped) {
      if (ok) {
         snprintf(tail, sizeof(tail), "judged=%u heap_tier=%u", judged, tier);
         d12p_ebar_result(idx, "aliased_discard", 1, tail);
      } else {
         d12p_ebar_result(idx, "aliased_discard", 0, why[0] != '\0' ? why : "setup failed");
      }
   }

   d12p_ebar_pass_destroy(&pass);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* 两类列表上的别名丢弃与整张读回。copy_list 为假时使用计算列表、普通堆与放置
 * 缓冲；为真时使用复制列表与只纹理堆，纹理 A 带 RT 标志，堆在所有适配器上都用
 * ALLOW_ONLY_RT_DS_TEXTURES。两项都让旧数据与 D32_FLOAT 深度模板纹理 B 共用偏移 0，
 * 再以 DISCARD 激活 B，整张复制进回读缓冲并统计行内非零字节。 */
static void
d12p_ebar_aliased_depth(unsigned idx, ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type)
{
   const int copy_list = type == D3D12_COMMAND_LIST_TYPE_COPY;
   const char *test = copy_list ? "aliased_discard_copy" : "aliased_discard_compute";
   D12P_EBAR_PASS pass;
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC legacy_a, legacy_b;
   D3D12_RESOURCE_DESC1 adesc, bdesc;
   D3D12_RESOURCE_ALLOCATION_INFO info_a, info_b;
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp_a, fp_b;
   D3D12_BARRIER_SUBRESOURCE_RANGE all;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *a = NULL, *b = NULL, *up = NULL, *rb = NULL;
   unsigned char *pattern = NULL;
   void *p = NULL;
   UINT rows_a = 0, rows_b = 0;
   UINT64 total_a = 0, total_b = 0;
   UINT64 bytes = 0, nonzero = 0;
   unsigned tier = 0;
   const char *stage = "";
   char why[224] = "";
   char tail[160] = "";
   HRESULT opts_hr, pass_hr, heap_hr = E_FAIL, a_hr = E_FAIL, b_hr = E_FAIL;
   HRESULT up_hr = E_FAIL, rb_hr = E_FAIL, read_hr = E_FAIL;
   int tier_ok, ok = 1, skipped = 0;

   memset(&info_a, 0, sizeof(info_a));
   memset(&info_b, 0, sizeof(info_b));
   memset(&hdesc, 0, sizeof(hdesc));
   memset(&fp_a, 0, sizeof(fp_a));
   memset(&fp_b, 0, sizeof(fp_b));
   memset(&all, 0, sizeof(all));
   all.IndexOrFirstMipLevel = 0xFFFFFFFFu;

   pass_hr = d12p_ebar_pass_create(dev, type, &pass, &stage);
   memset(&opts, 0, sizeof(opts));
   opts_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   if (SUCCEEDED(opts_hr))
      tier = (unsigned)opts.ResourceHeapTier;
   tier_ok = SUCCEEDED(opts_hr) && tier >= 2u;

   if (tier_ok && SUCCEEDED(pass_hr)) {
      d12p_tex_texture_desc(&legacy_b, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_EBAR_TEX_SIZE,
                            D12P_EBAR_TEX_SIZE, 1, 1, DXGI_FORMAT_D32_FLOAT, 1,
                            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
      dev->lpVtbl->GetResourceAllocationInfo(dev, &info_b, 0, 1, &legacy_b);
      if (copy_list) {
         d12p_tex_texture_desc(&legacy_a, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_EBAR_TEX_SIZE,
                               D12P_EBAR_TEX_SIZE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
                               D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
         dev->lpVtbl->GetResourceAllocationInfo(dev, &info_a, 0, 1, &legacy_a);
      } else {
         info_a.SizeInBytes = D12P_EBAR_PLACED_BYTES;
      }

      hdesc.SizeInBytes = D12P_EBAR_PLACED_BYTES;
      if (info_a.SizeInBytes > hdesc.SizeInBytes && info_a.SizeInBytes != UINT64_MAX)
         hdesc.SizeInBytes = info_a.SizeInBytes;
      if (info_b.SizeInBytes > hdesc.SizeInBytes && info_b.SizeInBytes != UINT64_MAX)
         hdesc.SizeInBytes = info_b.SizeInBytes;
      hdesc.SizeInBytes = d12p_tex_round_up(hdesc.SizeInBytes);
      hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
      hdesc.Properties.CreationNodeMask = 1;
      hdesc.Properties.VisibleNodeMask = 1;
      /* 只设 DENY_BUFFERS 的堆会被运行时拒绝；只纹理堆不放缓冲，仍由驱动
       * 在丢弃写零时按需建立覆盖整个堆的 VkBuffer。 */
      hdesc.Flags = copy_list ? D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES : D3D12_HEAP_FLAG_NONE;
      stage = "heap";
      heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
      if (SUCCEEDED(heap_hr) && heap == NULL)
         heap_hr = E_FAIL;

      if (SUCCEEDED(heap_hr)) {
         if (copy_list) {
            d12p_ebar_texture_desc1(&adesc, D12P_EBAR_TEX_SIZE, D12P_EBAR_TEX_SIZE, 1,
                                    DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            stage = "placed_tex_a";
            a_hr = d12p_ebar_placed(pass.dev10, heap, 0, &adesc, D3D12_BARRIER_LAYOUT_COMMON, &a);
         } else {
            d12p_ebar_buffer_desc1(&adesc, D12P_EBAR_PLACED_BYTES, D3D12_RESOURCE_FLAG_NONE);
            stage = "placed_buffer";
            a_hr = d12p_ebar_placed(pass.dev10, heap, 0, &adesc, D3D12_BARRIER_LAYOUT_UNDEFINED, &a);
         }
         if (SUCCEEDED(a_hr) && a == NULL)
            a_hr = E_FAIL;
      }
      if (SUCCEEDED(a_hr)) {
         d12p_ebar_texture_desc1(&bdesc, D12P_EBAR_TEX_SIZE, D12P_EBAR_TEX_SIZE, 1,
                                 DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
         stage = "placed_tex_b";
         b_hr = d12p_ebar_placed(pass.dev10, heap, 0, &bdesc, D3D12_BARRIER_LAYOUT_UNDEFINED, &b);
         if (SUCCEEDED(b_hr) && b == NULL)
            b_hr = E_FAIL;
      }
      if (SUCCEEDED(b_hr)) {
         dev->lpVtbl->GetCopyableFootprints(dev, &legacy_b, 0, 1, 0, &fp_b, &rows_b, NULL, &total_b);
         if (copy_list)
            dev->lpVtbl->GetCopyableFootprints(dev, &legacy_a, 0, 1, 0, &fp_a, &rows_a, NULL, &total_a);
         if (total_b == 0 || rows_b == 0 || (copy_list && (total_a == 0 || rows_a == 0)))
            b_hr = E_FAIL;
      }
      if (SUCCEEDED(b_hr)) {
         pattern = (unsigned char *)malloc((size_t)D12P_EBAR_PLACED_BYTES);
         if (pattern == NULL) {
            up_hr = E_OUTOFMEMORY;
         } else {
            UINT32 s = 0x12345678u;

            for (unsigned i = 0; i < D12P_EBAR_PLACED_BYTES; i++) {
               s = s * 1664525u + 1013904223u;
               pattern[i] = (unsigned char)(s >> 24);
            }
            stage = "upload";
            up_hr = d12p_ebar_upload(pass.dev10, pattern, D12P_EBAR_PLACED_BYTES, &up);
            free(pattern);
            pattern = NULL;
         }
      }
      if (SUCCEEDED(up_hr)) {
         stage = "readback";
         rb_hr = d12p_ebar_readback(pass.dev10, total_b, &rb);
         if (SUCCEEDED(rb_hr) && rb == NULL)
            rb_hr = E_FAIL;
      }
   }

   printf("D12P-EBAR a%u test=%s stage=setup pass_hr=0x%08lx heap_tier_hr=0x%08lx heap_tier=%u "
          "heap_flags=0x%x heap_bytes=%llu alloc_a=%llu alloc_b=%llu heap_hr=0x%08lx a_hr=0x%08lx "
          "b_hr=0x%08lx upload_hr=0x%08lx rb_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n",
          idx, test, (unsigned long)pass_hr, (unsigned long)opts_hr, tier, (unsigned)hdesc.Flags,
          (unsigned long long)hdesc.SizeInBytes, (unsigned long long)info_a.SizeInBytes,
          (unsigned long long)info_b.SizeInBytes, (unsigned long)heap_hr, (unsigned long)a_hr,
          (unsigned long)b_hr, (unsigned long)up_hr, (unsigned long)rb_hr,
          fp_b.Footprint.RowPitch, rows_b, (unsigned long long)total_b);

   if (!tier_ok) {
      char detail[160];

      snprintf(detail, sizeof(detail), "test=%s reason=%s heap_tier=%u heap_tier_hr=0x%08lx", test,
               FAILED(opts_hr) ? "heap_tier_hr" : "heap_tier1", tier, (unsigned long)opts_hr);
      d12p_ebar_skip(idx, detail);
      skipped = 1;
      ok = 0;
   } else {
      if (FAILED(pass_hr))
         snprintf(why, sizeof(why), "pass stage=%s hr=0x%08lx", stage, (unsigned long)pass_hr);
      else if (FAILED(heap_hr))
         snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
      else if (FAILED(a_hr))
         snprintf(why, sizeof(why), "resource_a stage=%s hr=0x%08lx", stage, (unsigned long)a_hr);
      else if (FAILED(b_hr))
         snprintf(why, sizeof(why), "resource_b_or_footprint stage=%s hr=0x%08lx", stage, (unsigned long)b_hr);
      else if (FAILED(up_hr))
         snprintf(why, sizeof(why), "upload_hr=0x%08lx", (unsigned long)up_hr);
      else if (FAILED(rb_hr))
         snprintf(why, sizeof(why), "readback_hr=0x%08lx", (unsigned long)rb_hr);
      if (why[0] != '\0')
         ok = 0;
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      if (copy_list) {
         memset(&dst, 0, sizeof(dst));
         dst.pResource = a;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = 0;
         memset(&src, 0, sizeof(src));
         src.pResource = up;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp_a;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
         d12p_ebar_texture_barrier(pass.list7, a, &all, D3D12_BARRIER_SYNC_COPY,
                                   D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_LAYOUT_COMMON,
                                   D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS,
                                   D3D12_BARRIER_LAYOUT_UNDEFINED, D3D12_TEXTURE_BARRIER_FLAG_NONE);
         d12p_ebar_texture_barrier(pass.list7, b, &all, D3D12_BARRIER_SYNC_NONE,
                                   D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_LAYOUT_UNDEFINED,
                                   D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE,
                                   D3D12_BARRIER_LAYOUT_COMMON, D3D12_TEXTURE_BARRIER_FLAG_DISCARD);
      } else {
         cl->lpVtbl->CopyBufferRegion(cl, a, 0, up, 0, D12P_EBAR_PLACED_BYTES);
         d12p_ebar_buffer_barrier(pass.list7, a, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST,
                                  D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS);
         d12p_ebar_texture_barrier(pass.list7, b, &all, D3D12_BARRIER_SYNC_NONE,
                                   D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_LAYOUT_UNDEFINED,
                                   D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE,
                                   D3D12_BARRIER_LAYOUT_COPY_SOURCE, D3D12_TEXTURE_BARRIER_FLAG_DISCARD);
      }

      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp_b;
      memset(&src, 0, sizeof(src));
      src.pResource = b;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = 0;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);

      ok = d12p_ebar_execute(idx, test, dev, &pass, "run", why, sizeof(why));
      if (ok) {
         read_hr = d12p_ebar_map(rb, (SIZE_T)total_b, &p);
         if (SUCCEEDED(read_hr) && p == NULL)
            read_hr = E_FAIL;
         if (SUCCEEDED(read_hr)) {
            const UINT64 row_bytes = (UINT64)fp_b.Footprint.Width * 4u;

            bytes = row_bytes * rows_b;
            for (unsigned y = 0; y < rows_b; y++) {
               const unsigned char *row = (const unsigned char *)p + (SIZE_T)fp_b.Offset +
                                          (SIZE_T)y * fp_b.Footprint.RowPitch;

               for (UINT64 i = 0; i < row_bytes; i++)
                  nonzero += row[i] != 0;
            }
            rb->lpVtbl->Unmap(rb, 0, NULL);
            p = NULL;
         }
         printf("D12P-EBAR a%u test=%s stage=read read_hr=0x%08lx bytes=%llu nonzero=%llu\n",
                idx, test, (unsigned long)read_hr, (unsigned long long)bytes,
                (unsigned long long)nonzero);
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         }
      }
   }

   if (!skipped) {
      if (ok) {
         snprintf(tail, sizeof(tail), "bytes=%llu nonzero=%llu heap_tier=%u",
                  (unsigned long long)bytes, (unsigned long long)nonzero, tier);
         d12p_ebar_result(idx, test, 1, tail);
      } else {
         d12p_ebar_result(idx, test, 0, why[0] != '\0' ? why : "setup failed");
      }
   }

   d12p_ebar_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (b != NULL)
      b->lpVtbl->Release(b);
   if (a != NULL)
      a->lpVtbl->Release(a);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

static void
d12p_ebar_aliased_discard_compute(unsigned idx, ID3D12Device *dev)
{
   d12p_ebar_aliased_depth(idx, dev, D3D12_COMMAND_LIST_TYPE_COMPUTE);
}

static void
d12p_ebar_aliased_discard_copy(unsigned idx, ID3D12Device *dev)
{
   d12p_ebar_aliased_depth(idx, dev, D3D12_COMMAND_LIST_TYPE_COPY);
}

/* -ebar 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_ebar_tests[] = {
   { "buffer_uav_to_srv", d12p_ebar_buffer_uav_to_srv, NULL },
   { "global_uav", d12p_ebar_global_uav, NULL },
   { "texture_rt_to_srv", d12p_ebar_texture_rt_to_srv, NULL },
   { "subresource_range", d12p_ebar_subresource_range, NULL },
   { "aliased_discard", d12p_ebar_aliased_discard, NULL },
   { "aliased_discard_compute", d12p_ebar_aliased_discard_compute, NULL },
   { "aliased_discard_copy", d12p_ebar_aliased_discard_copy, NULL },
};

/* ---- 组运行器 --------------------------------------------------------------
 * 每个目标适配器建一次 11_0 设备：本组要在直接队列上画、派发与拷贝。设备建不成、
 * 适配器最高只到核心级或给了 -core、OPTIONS12 不报增强屏障、取不到
 * ID3D12GraphicsCommandList7 或 ID3D12Device10 时整组不运行，打印 enhanced_barriers=
 * 行与一行 SKIP，不计数。换设备的规则与其它图形组相同：每个子测试开始前设备被移除时
 * 重建一台 11_0 设备。 */
static int
d12p_ebar_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   int ran = 0;

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_CTX ctx;
      D3D12_FEATURE_DATA_D3D12_OPTIONS12 opt12;
      ID3D12Device *dev = NULL;
      ID3D12GraphicsCommandList7 *probe7 = NULL;
      ID3D12Device10 *probe10 = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0;
      const char *prev = "create";
      HRESULT hr, opt_hr;

      /* 目标与 -gfx 组相同：硬件适配器；给 -warp 时只有 WARP 适配器 */
      if (!g_warp && g_ad[i].software)
         continue;
      hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);
      printf("D12P-CREATE a%u via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (dev == NULL) {
         char detail[96];

         printf("D12P-EBAR a%u enhanced_barriers=0 device_hr=0x%08lx\n", idx, (unsigned long)hr);
         snprintf(detail, sizeof(detail), "reason=device_create_11_0 hr=0x%08lx", (unsigned long)hr);
         d12p_ebar_skip(idx, detail);
         continue;
      }
      memset(&ctx, 0, sizeof(ctx));
      ctx.dxgi = g_ad[i].dxgi;
      d12p_devcaps(dev, &ctx.caps);
      d12p_caps_line(idx, &ctx.caps);
      if (d12p_caps_core_only(&ctx.caps)) {
         printf("D12P-EBAR a%u enhanced_barriers=0 reason=core_level\n", idx);
         d12p_ebar_skip(idx, "reason=core_level");
         dev->lpVtbl->Release(dev);
         continue;
      }
      memset(&opt12, 0, sizeof(opt12));
      opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS12, &opt12, (UINT)sizeof(opt12));
      {
         D12P_EBAR_PASS probe;
         const char *probe_stage = "";

         if (SUCCEEDED(d12p_ebar_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &probe, &probe_stage)) && probe.list7 != NULL) {
            probe7 = probe.list7;
            probe.list7 = NULL;
         }
         if (probe.dev10 != NULL) {
            probe10 = probe.dev10;
            probe.dev10 = NULL;
         }
         d12p_ebar_pass_destroy(&probe);
      }
      {
         const int enhanced = (SUCCEEDED(opt_hr) && opt12.EnhancedBarriersSupported) ? 1 : 0;

         printf("D12P-EBAR a%u enhanced_barriers=%d options12_hr=0x%08lx list7=%s device10=%s\n", idx, enhanced,
                (unsigned long)opt_hr, probe7 != NULL ? "1" : "0", probe10 != NULL ? "1" : "0");
         if (!enhanced || probe7 == NULL) {
            d12p_ebar_skip(idx, "reason=enhanced_barriers_not_supported");
            if (probe7 != NULL)
               probe7->lpVtbl->Release(probe7);
            if (probe10 != NULL)
               probe10->lpVtbl->Release(probe10);
            dev->lpVtbl->Release(dev);
            continue;
         }
         if (probe10 == NULL) {
            d12p_ebar_skip(idx, "reason=device10_unavailable");
            probe7->lpVtbl->Release(probe7);
            dev->lpVtbl->Release(dev);
            continue;
         }
         probe7->lpVtbl->Release(probe7);
         probe10->lpVtbl->Release(probe10);
      }

      ran = 1;
      for (unsigned t = 0; t < group->n; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         if (!d12p_gfx_ensure_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }
   return ran;
}

static const D12P_GROUP d12p_ebar_group = {
   d12p_ebar_tests, (unsigned)(sizeof(d12p_ebar_tests) / sizeof(d12p_ebar_tests[0])), NULL,
};

#endif

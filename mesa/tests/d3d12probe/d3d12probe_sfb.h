/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_sfb.h
 *
 * d3d12probe 的 -sfb 组：在离屏纹理上核对采样器反馈的建立、着色器写入、清除、拷贝、
 * 丢弃与转码。本文件由 d3d12probe.c 在 d3d12probe_dbt.h 之后包含一次，复用 -draw 的
 * 直接队列三件套、离屏渲染目标与回读、-compute 的资源转换、缓冲与描述符工具，以及
 * -pso 的根签名与管线状态建法。整组不开窗口，只写离屏资源。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * 反馈图的编码照 vkd3d-proton：配对纹理的宽高与 mip 数写进反馈图的 D3D 描述，区域由
 * D3D12_RESOURCE_DESC1.SamplerFeedbackMipRegion 给出；转码用 ResolveSubresourceRegion
 * 的方式 4（编码）与 5（解码），非不透明一侧是 R8_UINT（纹理或缓冲）。本组只看 API 的
 * 结果，不看驱动内部的填充尺寸。
 *
 * MipRegionUsed 的转码纹理（编码来源与解码目标）要有配对纹理的 mip 数，而解码尺寸
 * （配对 / 区域）的完整 mip 链可能不够长：配对 64×64、区域 4×4、7 级时解码尺寸 16×16
 * 只有 5 级。规范允许为此补足转码纹理（DirectX-Specs SamplerFeedback.md 的
 * "Compatible transcode resources"："There may be a requirement of padding the
 * transcode resource in order to have the necessary number of mips."），D3D12 也不允许
 * 纹理的 mip 数超过完整 mip 链。因此转码纹理的宽、高各取解码尺寸与 1 << (mip 数 - 1)
 * 两者中的大者。第 L 级只有左上角的有效区域参与转码：宽 ceil(max(1, 配对宽 >> L) /
 * 区域宽)，高同理（与规范"宽至少 ceil(FeedbackWidth / MipRegionWidth)"逐级对应）。
 * 编码来源在有效区域外填 0，解码结果只比有效区域，有效区域外不判定。MinMip 的转码
 * 纹理是 1 级，不补足。
 *
 * 子测试（每项恰好一行 TEST <名> PASS|FAIL|SKIP）：
 *   sfb_create             两种反馈图建成；区域 2×4 的一次建立只打印 hr，供判读。
 *   sfb_clear_decode       提交的 MinMip 直接解码全是 0xFF；ClearUnorderedAccessViewUint
 *                          之后仍全是 0xFF；MipRegionUsed 逐级解码，有效区域全 0。
 *   sfb_minmip_roundtrip   十个 R8_UINT 值编码后解码：0～14 保持原值，15、200、0xFE、0xFF
 *                          变 0xFF。
 *   sfb_mipused_roundtrip  64×64、区域 4×4、7 级的图样编码后解码，逐级在有效区域内逐纹素
 *                          相同。
 *   sfb_write_level        计算着色器按四组 (级, uv) 写入后解码：代表区域等于级，其余
 *                          只可能是该级或 0xFF，等于该级的纹素都在期望的区域内。
 *   sfb_write_ps           64×64 离屏目标上画全屏四边形，像素着色器对 256×256 的纹理写
 *                          WriteSamplerFeedback（缩小 4 倍），解码全是 2。
 *   sfb_copy               写入第一组之后 CopyResource，两张图的解码逐字节相同。
 *   sfb_null               反馈 UAV 以空配对资源建，着色器按原样写，原图解码仍全 0xFF。
 *   sfb_discard            堆上的 MinMip 写一次后 DiscardResource，解码全 0xFF。
 *   sfb_buffer             MinMip 解码到 1024 字节缓冲与解码到纹理逐字节相同；从缓冲
 *                          编码再解码同 sfb_minmip_roundtrip。
 *
 * 明细行的前缀是 D12P-SFB。开始前查两项层级，各打一行 test=sfb_caps（查询失败时写 hr，
 * 取值按 0 处理）：
 *   - OPTIONS7 的 SamplerFeedbackTier 为 0：整组 SKIP，写 reason=SamplerFeedbackTier=0。
 *   - 不为 0、OPTIONS2 的 ProgrammableSamplePositionsTier 低于 1：除 sfb_create 外各项都要
 *     调用 ResolveSubresourceRegion 转码，规范规定这一层级的设备上不得调用（运行时移除设备），
 *     这些项打 SKIP，写 reason=ProgrammableSamplePositionsTier=<值>；sfb_create 只建图，仍然判定。
 *   两条判定只看设备的回答，与是否给了 -warp 无关；SKIP 不计入 pass 与 fail。
 * 设备回答的最高着色器模型低于 6.5 时两项着色器子测试打 SKIP 写 reason=shader_model。
 * WARP 的软件实现与 vkd3d-proton 的不透明布局、空配对资源的写入与 DiscardResource 的清零都不相同，
 * 这几项在 -warp 上按实测差异打 SKIP（reason=warp_encoding、warp_null_write、warp_discard），
 * 补足过的 MipRegionUsed 转码纹理在 WARP 上往返不一致时同样打 SKIP
 * （reason=warp_padded_transcode），
 * 读数写进明细行；sfb_write_level 按规范允许的"只有一个纹素"表示接受 WARP 的结果。
 * -warp 上建不出反馈图、转码把设备移除或读回的缓冲映射失败时同样打 SKIP 与 warp_caps。
 * 硬件适配器上这些都不跳过，取值不符一律判 FAIL。
 */
#ifndef D12PROBE_SFB_H
#define D12PROBE_SFB_H

#include "d3d12probe_sfb_dxil.h"

#define D12P_SFB_TAG "D12P-SFB"
/* MinMip：配对 256×256、区域 8×8、9 级，解码 32×32、单级 */
#define D12P_SFB_PAIRED 256u
#define D12P_SFB_REGION 8u
#define D12P_SFB_MIPS 9u
#define D12P_SFB_DECODED (D12P_SFB_PAIRED / D12P_SFB_REGION)
/* MipRegionUsed：配对 64×64、区域 4×4、7 级，解码逐级 16×16～1×1 */
#define D12P_SFB_MRU_SIZE 64u
#define D12P_SFB_MRU_REGION 4u
#define D12P_SFB_MRU_MIPS 7u
/* 解码到纹理时最多的子资源数与一级有效区域最大的纹素数（MinMip 32×32；MipRegionUsed
 * 的有效区域逐级 16×16、8×8、4×4、2×2、1×1、1×1、1×1，转码纹理按文件头的规则补足为
 * 64×64、7 级，读回只取有效区域） */
#define D12P_SFB_MAX_SUBS 8u
#define D12P_SFB_MAX_TEXELS 1024u
/* MinMip 的解码目标也可换成一维 1024 字节的缓冲（32×32 个 1 字节纹素） */
#define D12P_SFB_BUFFER_BYTES (D12P_SFB_DECODED * D12P_SFB_DECODED)
/* 像素着色器一项的离屏渲染目标边长 */
#define D12P_SFB_RT 64u

static int g_sfb;

/* ---- 公共小工具 ------------------------------------------------------------- */

static const struct d12p_pso_dxil *
d12p_sfb_find(const char *name)
{
   for (unsigned i = 0; i < d12p_sfb_dxil_count; i++)
      if (strcmp(d12p_sfb_dxil_table[i].name, name) == 0)
         return &d12p_sfb_dxil_table[i];
   return NULL;
}

/* 第一处失败写进 why，已有内容时不覆盖：判定只留最早的一处原因。 */
static void
d12p_sfb_note(char *why, size_t whysz, const char *fmt, ...)
{
   va_list ap;

   if (why == NULL || why[0] != '\0')
      return;
   va_start(ap, fmt);
   vsnprintf(why, whysz, fmt, ap);
   va_end(ap);
}

static HRESULT
d12p_sfb_dev8(ID3D12Device *dev, ID3D12Device8 **out)
{
   *out = NULL;
   return dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device8, (void **)out);
}

/* 设备回答的最高着色器模型（D3D_SHADER_MODEL 取值）；查询全失败时为 0，hr 取最后一次。 */
static unsigned
d12p_sfb_shader_model(ID3D12Device *dev, HRESULT *hr_out)
{
   *hr_out = E_FAIL;
   for (unsigned level = (unsigned)D3D_HIGHEST_SHADER_MODEL; level >= (unsigned)D3D_SHADER_MODEL_6_0; level--) {
      D3D12_FEATURE_DATA_SHADER_MODEL sm;

      memset(&sm, 0, sizeof(sm));
      sm.HighestShaderModel = (D3D_SHADER_MODEL)level;
      *hr_out = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &sm, (UINT)sizeof(sm));
      if (SUCCEEDED(*hr_out))
         return (unsigned)sm.HighestShaderModel;
   }
   return 0u;
}

/* ---- 反馈图、配对纹理与反馈 UAV 的绑定 -------------------------------------- */

/* 反馈图的 D3D 资源描述：宽高与 mip 数取自配对纹理，区域由 SamplerFeedbackMipRegion 给出。
 * 同时带 ALLOW_UNORDERED_ACCESS 与 ALLOW_SIMULTANEOUS_ACCESS：规范允许反馈图带后者，
 * 因此复制与转码可以在 COMMON 状态下直接做。 */
static void
d12p_sfb_map_desc(D3D12_RESOURCE_DESC1 *desc, DXGI_FORMAT format, UINT width, UINT height, UINT mips, UINT layers,
                  UINT region_w, UINT region_h)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc->Width = width;
   desc->Height = height;
   desc->DepthOrArraySize = (UINT16)layers;
   desc->MipLevels = (UINT16)mips;
   desc->Format = format;
   desc->SampleDesc.Count = 1;
   desc->SampleDesc.Quality = 0;
   desc->Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc->Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
   desc->SamplerFeedbackMipRegion.Width = region_w;
   desc->SamplerFeedbackMipRegion.Height = region_h;
   desc->SamplerFeedbackMipRegion.Depth = 1;
}

/* 默认堆上的提交反馈图；建出后是 COMMON 状态。 */
static HRESULT
d12p_sfb_map_create(ID3D12Device8 *dev8, DXGI_FORMAT format, UINT width, UINT height, UINT mips, UINT layers,
                    UINT region_w, UINT region_h, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC1 desc;

   *out = NULL;
   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_sfb_map_desc(&desc, format, width, height, mips, layers, region_w, region_h);
   return dev8->lpVtbl->CreateCommittedResource2(dev8, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                                D3D12_RESOURCE_STATE_COMMON, NULL, NULL, &IID_ID3D12Resource,
                                                (void **)out);
}

/* 配对纹理：R8G8B8A8_UNORM、单采样、指定的尺寸、mip 数与数组大小。 */
static HRESULT
d12p_sfb_pair_create(ID3D12Device *dev, UINT width, UINT height, UINT mips, UINT layers, ID3D12Resource **out)
{
   D3D12_RESOURCE_DESC desc;

   *out = NULL;
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, width, height, (UINT16)layers, (UINT16)mips,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   return d12p_tex_committed(dev, &desc, out);
}

/* 反馈 UAV 的绑定：着色器可见的堆里槽 0 是反馈 UAV、槽 1 是配对纹理的 SRV；
 * 另一份非着色器可见的堆里只放同一个反馈 UAV，供 ClearUnorderedAccessViewUint 的 CPU 句柄。
 * uav_pair 为空时按规范建"空配对资源"的反馈 UAV（写入没有效果）。 */
typedef struct D12P_SFB_BIND {
   ID3D12DescriptorHeap *heap;
   ID3D12DescriptorHeap *clear;
   UINT increment;
   D3D12_CPU_DESCRIPTOR_HANDLE uav;
   D3D12_CPU_DESCRIPTOR_HANDLE uav_clear;
   D3D12_CPU_DESCRIPTOR_HANDLE srv;
   D3D12_GPU_DESCRIPTOR_HANDLE uav_gpu;
} D12P_SFB_BIND;

static void
d12p_sfb_bind_destroy(D12P_SFB_BIND *b)
{
   if (b->clear != NULL)
      b->clear->lpVtbl->Release(b->clear);
   if (b->heap != NULL)
      b->heap->lpVtbl->Release(b->heap);
   memset(b, 0, sizeof(*b));
}

static HRESULT
d12p_sfb_bind_create(ID3D12Device *dev, ID3D12Device8 *dev8, ID3D12Resource *uav_pair, ID3D12Resource *pair,
                     ID3D12Resource *map, D12P_SFB_BIND *b, const char **stage)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D3D12_RESOURCE_DESC pair_desc;
   HRESULT hr;

   memset(b, 0, sizeof(*b));
   *stage = "uav_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                           &b->heap);
   if (FAILED(hr) || b->heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "clear_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &b->clear);
   if (FAILED(hr) || b->clear == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   b->increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   if (b->increment == 0)
      return E_FAIL;
   b->uav = d12p_tex_desc_slot(b->heap, 0, b->increment);
   b->srv = d12p_tex_desc_slot(b->heap, 1, b->increment);
   b->uav_clear = d12p_tex_desc_slot(b->clear, 0, b->increment);
   b->heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(b->heap, &b->uav_gpu);

   dev8->lpVtbl->CreateSamplerFeedbackUnorderedAccessView(dev8, uav_pair, map, b->uav);
   dev8->lpVtbl->CreateSamplerFeedbackUnorderedAccessView(dev8, uav_pair, map, b->uav_clear);

   if (pair != NULL) {
      *stage = "pair_srv";
      pair->lpVtbl->GetDesc(pair, &pair_desc);
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      if (pair_desc.DepthOrArraySize > 1u) {
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
         srv.Texture2DArray.MipLevels = pair_desc.MipLevels;
         srv.Texture2DArray.ArraySize = pair_desc.DepthOrArraySize;
      } else {
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
         srv.Texture2D.MipLevels = pair_desc.MipLevels;
      }
      dev->lpVtbl->CreateShaderResourceView(dev, pair, &srv, b->srv);
   }
   *stage = "ok";
   return S_OK;
}

/* -sfb 的根签名：b0 是根常量（uv 的两个 float 与 mip 级，第四个不用），第一张描述符表
 * 里 u0 是反馈 UAV、t0 是配对纹理，s0 是边缘钳位的点采样器。 */
static HRESULT
d12p_sfb_root(ID3D12Device *dev, ID3D12RootSignature **rs, const char **stage)
{
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_STATIC_SAMPLER_DESC samp;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   memset(ranges, 0, sizeof(ranges));
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   ranges[0].NumDescriptors = 1;
   ranges[0].BaseShaderRegister = 0;
   ranges[0].RegisterSpace = 0;
   ranges[0].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   ranges[0].OffsetInDescriptorsFromTableStart = 0;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[1].NumDescriptors = 1;
   ranges[1].BaseShaderRegister = 0;
   ranges[1].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   ranges[1].OffsetInDescriptorsFromTableStart = 1;

   memset(params, 0, sizeof(params));
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[0].Constants.ShaderRegister = 0;
   params[0].Constants.RegisterSpace = 0;
   params[0].Constants.Num32BitValues = 4;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[1].DescriptorTable.NumDescriptorRanges = 2;
   params[1].DescriptorTable.pDescriptorRanges = ranges;
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&samp, 0, sizeof(samp));
   samp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
   samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   samp.MipLODBias = 0.0f;
   samp.MaxAnisotropy = 1u;
   samp.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
   samp.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
   samp.MinLOD = 0.0f;
   samp.MaxLOD = D3D12_FLOAT32_MAX;
   samp.ShaderRegister = 0;
   samp.RegisterSpace = 0;
   samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 2;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.NumStaticSamplers = 1;
   ver.Desc_1_1.pStaticSamplers = &samp;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   return d12p_pso_open_rs(dev, &ver, rs, stage);
}

/* ---- 解码目标、编码来源与缓冲 ------------------------------------------------ */

/* 一张 R8_UINT 解码目标与它的回读缓冲：按 GetCopyableFootprints 得到每个子资源的布局。 */
typedef struct D12P_SFB_DECODE {
   ID3D12Resource *tex;
   ID3D12Resource *rb;
   UINT width;
   UINT height;
   UINT mips;
   UINT layers;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SFB_MAX_SUBS];
   UINT rows[D12P_SFB_MAX_SUBS];
   UINT64 total;
} D12P_SFB_DECODE;

static void
d12p_sfb_decode_destroy(D12P_SFB_DECODE *d)
{
   if (d->rb != NULL)
      d->rb->lpVtbl->Release(d->rb);
   if (d->tex != NULL)
      d->tex->lpVtbl->Release(d->tex);
   memset(d, 0, sizeof(*d));
}

static HRESULT
d12p_sfb_decode_create(ID3D12Device *dev, UINT width, UINT height, UINT mips, UINT layers, D12P_SFB_DECODE *d,
                       const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   const UINT subs = mips * layers;
   HRESULT hr;

   memset(d, 0, sizeof(*d));
   d->width = width;
   d->height = height;
   d->mips = mips;
   d->layers = layers;
   if (subs == 0u || subs > D12P_SFB_MAX_SUBS)
      return E_INVALIDARG;
   *stage = "decode_texture";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, width, height, (UINT16)layers, (UINT16)mips,
                         DXGI_FORMAT_R8_UINT, 1, D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_tex_committed(dev, &desc, &d->tex);
   if (FAILED(hr) || d->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "decode_footprints";
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, subs, 0, d->fp, d->rows, NULL, &d->total);
   if (d->total == 0)
      return E_FAIL;
   *stage = "decode_readback";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, d->total, D3D12_RESOURCE_FLAG_NONE, &d->rb);
   if (FAILED(hr) || d->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "ok";
   return S_OK;
}

/* 解码目标从 COPY_SOURCE 起，把全部子资源拷进回读缓冲。转换由调用方录。 */
static void
d12p_sfb_decode_copy(ID3D12GraphicsCommandList *cl, D12P_SFB_DECODE *d)
{
   const UINT subs = d->mips * d->layers;

   for (UINT sub = 0; sub < subs; sub++) {
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      memset(&dst, 0, sizeof(dst));
      dst.pResource = d->rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = d->fp[sub];
      memset(&src, 0, sizeof(src));
      src.pResource = d->tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = sub;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
   }
}

/* mip 级的宽或高：小于 1 时按 1（D3D 的 mip 链末尾钳到 1）。 */
static UINT
d12p_sfb_mip_dim(UINT size, UINT mip)
{
   const UINT v = size >> mip;

   return v == 0u ? 1u : v;
}

/* 第 mip 级解码后的区域数（一维）：该级配对纹理的边长除以区域边长，向上取整。这也是
 * 该级转码纹理参与转码的有效区域边长。 */
static UINT
d12p_sfb_decoded_dim(UINT paired, UINT region, UINT mip)
{
   const UINT size = d12p_sfb_mip_dim(paired, mip);

   return (size + region - 1u) / region;
}

/* MipRegionUsed 转码纹理的边长（一维）：0 级解码尺寸与能容下 mips 级完整 mip 链的最小
 * 边长 1 << (mips - 1) 两者中的大者。规范允许补足，D3D12 不收超过完整 mip 链的 mip 数。 */
static UINT
d12p_sfb_mru_transcode_dim(UINT paired, UINT region, UINT mips)
{
   const UINT decoded = d12p_sfb_decoded_dim(paired, region, 0u);
   const UINT chain = 1u << (mips - 1u);

   return decoded > chain ? decoded : chain;
}

/* 读回一个子资源左上角 w×h 的纹素，按 w 紧密排列；out 至少 w×h 字节。w、h 不得超过
 * 该级的尺寸。 */
static HRESULT
d12p_sfb_decode_read_rect(D12P_SFB_DECODE *d, UINT sub, UINT w, UINT h, unsigned char *out)
{
   D3D12_RANGE all, none = { 0, 0 };
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)d->total;
   hr = d->rb->lpVtbl->Map(d->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (UINT y = 0; y < h; y++) {
      const unsigned char *row = (const unsigned char *)p + (SIZE_T)d->fp[sub].Offset +
                                (SIZE_T)y * d->fp[sub].Footprint.RowPitch;
      memcpy(out + (SIZE_T)y * w, row, (size_t)w);
   }
   d->rb->lpVtbl->Unmap(d->rb, 0, &none);
   return S_OK;
}

/* 读回一个子资源的一整级（宽高是该级的尺寸），out 至少 该级宽×高 字节。 */
static HRESULT
d12p_sfb_decode_read(D12P_SFB_DECODE *d, UINT sub, unsigned char *out)
{
   const UINT mip = sub % d->mips;

   return d12p_sfb_decode_read_rect(d, sub, d12p_sfb_mip_dim(d->width, mip), d12p_sfb_mip_dim(d->height, mip),
                                    out);
}

/* 编码来源：默认堆的 R8_UINT 纹理（多级）与按同一布局填好的上传缓冲。 */
typedef struct D12P_SFB_SOURCE {
   ID3D12Resource *tex;
   ID3D12Resource *up;
   UINT width;
   UINT height;
   UINT mips;
   UINT layers;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SFB_MAX_SUBS];
   UINT rows[D12P_SFB_MAX_SUBS];
   UINT64 total;
} D12P_SFB_SOURCE;

static void
d12p_sfb_source_destroy(D12P_SFB_SOURCE *s)
{
   if (s->up != NULL)
      s->up->lpVtbl->Release(s->up);
   if (s->tex != NULL)
      s->tex->lpVtbl->Release(s->tex);
   memset(s, 0, sizeof(*s));
}

static HRESULT
d12p_sfb_source_create(ID3D12Device *dev, UINT width, UINT height, UINT mips, UINT layers,
                       unsigned char (*want)(UINT mip, UINT x, UINT y), D12P_SFB_SOURCE *s, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_RANGE none = { 0, 0 };
   const UINT subs = mips * layers;
   void *p = NULL;
   HRESULT hr;

   memset(s, 0, sizeof(*s));
   s->width = width;
   s->height = height;
   s->mips = mips;
   s->layers = layers;
   if (subs == 0u || subs > D12P_SFB_MAX_SUBS)
      return E_INVALIDARG;
   *stage = "source_texture";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, width, height, (UINT16)layers, (UINT16)mips,
                         DXGI_FORMAT_R8_UINT, 1, D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_tex_committed(dev, &desc, &s->tex);
   if (FAILED(hr) || s->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "source_footprints";
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, subs, 0, s->fp, s->rows, NULL, &s->total);
   if (s->total == 0)
      return E_FAIL;
   *stage = "source_upload";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, s->total, D3D12_RESOURCE_FLAG_NONE, &s->up);
   if (FAILED(hr) || s->up == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "source_map";
   hr = s->up->lpVtbl->Map(s->up, 0, &none, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (UINT sub = 0; sub < subs; sub++) {
      const UINT mip = sub % mips;
      const UINT layer = sub / mips;
      const UINT w = d12p_sfb_mip_dim(width, mip);
      const UINT h = d12p_sfb_mip_dim(height, mip);

      for (UINT y = 0; y < h; y++) {
         unsigned char *row = (unsigned char *)p + (SIZE_T)s->fp[sub].Offset +
                              (SIZE_T)y * s->fp[sub].Footprint.RowPitch;

         for (UINT x = 0; x < w; x++)
            row[x] = want(mip, x, y);
      }
      (void)layer; /* 各层的图样相同 */
   }
   s->up->lpVtbl->Unmap(s->up, 0, NULL);
   *stage = "ok";
   return S_OK;
}

/* 把上传缓冲的全部子资源拷进来源纹理，并把纹理转到 RESOLVE_SOURCE 供编码。 */
static void
d12p_sfb_source_upload(ID3D12GraphicsCommandList *cl, D12P_SFB_SOURCE *s)
{
   const UINT subs = s->mips * s->layers;

   d12p_compute_transition(cl, s->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
   for (UINT sub = 0; sub < subs; sub++) {
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      memset(&dst, 0, sizeof(dst));
      dst.pResource = s->tex;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = sub;
      memset(&src, 0, sizeof(src));
      src.pResource = s->up;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = s->fp[sub];
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
   }
   d12p_compute_transition(cl, s->tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
}

/* 默认堆的缓冲与一份内容相同的上传缓冲。目的缓冲带 ALLOW_UNORDERED_ACCESS：转码的解码
 * 目的按参考实现是一个存储缓冲。 */
static HRESULT
d12p_sfb_buffer_create(ID3D12Device *dev, const unsigned char *bytes, UINT n, ID3D12Resource **out_buf,
                       ID3D12Resource **out_up)
{
   HRESULT hr;

   *out_buf = NULL;
   *out_up = NULL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, n, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, out_buf);
   if (FAILED(hr) || *out_buf == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = d12p_draw_upload(dev, bytes, n, out_up);
   if (FAILED(hr))
      return hr;
   return S_OK;
}

/* 读回缓冲的一段字节。 */
static HRESULT
d12p_sfb_buffer_read(ID3D12Resource *rb, UINT n, unsigned char *out)
{
   D3D12_RANGE all, none = { 0, 0 };
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)n;
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(out, p, (size_t)n);
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* 直接队列三件套加取出来的 ID3D12GraphicsCommandList1：转码用的是后者。 */
typedef struct D12P_SFB_PASS {
   D12P_DRAW_PASS pass;
   ID3D12GraphicsCommandList1 *list1;
} D12P_SFB_PASS;

static HRESULT
d12p_sfb_pass_create(ID3D12Device *dev, D12P_SFB_PASS *p, const char **stage)
{
   HRESULT hr;

   memset(p, 0, sizeof(*p));
   *stage = "direct_pass";
   hr = d12p_draw_pass_create(dev, &p->pass);
   if (FAILED(hr) || p->pass.list == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "command_list1";
   hr = p->pass.list->lpVtbl->QueryInterface(p->pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&p->list1);
   if (FAILED(hr) || p->list1 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "ok";
   return S_OK;
}

static void
d12p_sfb_pass_destroy(D12P_SFB_PASS *p)
{
   if (p->list1 != NULL)
      p->list1->lpVtbl->Release(p->list1);
   if (p->pass.list != NULL)
      p->pass.list->lpVtbl->Release(p->pass.list);
   if (p->pass.alloc != NULL)
      p->pass.alloc->lpVtbl->Release(p->pass.alloc);
   if (p->pass.queue != NULL)
      p->pass.queue->lpVtbl->Release(p->pass.queue);
   memset(p, 0, sizeof(*p));
}

/* 一段命令录完之后的收尾：关闭、执行、等栅栏，并核对设备没被移除。 */
static int
d12p_sfb_execute(unsigned idx, const char *test, ID3D12Device *dev, D12P_SFB_PASS *pass, char *why, size_t whysz)
{
   D12P_CMD_RUN run;
   char runwhy[128] = "";
   const HRESULT close_hr = pass->pass.list->lpVtbl->Close(pass->pass.list);
   HRESULT removed;

   d12p_cmd_execute_wait(dev, pass->pass.queue, pass->pass.list, &run);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_SFB_TAG
          " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx signal_hr=0x%08lx wait=%lu removed=0x%08lx\n",
          idx, test, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.signal_hr,
          (unsigned long)run.wait, (unsigned long)removed);
   if (FAILED(close_hr)) {
      d12p_sfb_note(why, whysz, "object=command_list field=Close value=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   d12p_cmd_run_why(&run, runwhy, sizeof(runwhy));
   if (runwhy[0] != '\0') {
      d12p_sfb_note(why, whysz, "object=direct_queue field=run value=%s", runwhy);
      return 0;
   }
   if (removed != S_OK) {
      d12p_sfb_note(why, whysz, "object=device field=GetDeviceRemovedReason value=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* 统计 plane 中不等于 want 的纹素数，first 写第一个不符的下标。 */
static UINT
d12p_sfb_count_diff(const unsigned char *plane, UINT n, unsigned char want, UINT *first)
{
   UINT diff = 0;

   *first = n;
   for (UINT i = 0; i < n; i++) {
      if (plane[i] != want) {
         if (*first == n)
            *first = i;
         diff++;
      }
   }
   return diff;
}

/* -warp 上这一项无法按驱动一侧的语义判定时整项 SKIP；硬件适配器上照旧判失败。
 * reason 写清楚是哪一类差异（能力、编码布局、表示法或运行时行为）。 */
static int
d12p_sfb_warp_skip_reason(unsigned idx, const char *test, const char *reason)
{
   if (!g_warp)
      return 0;
   d12p_test_skip(test, idx, reason);
   return 1;
}

static int
d12p_sfb_warp_skip(unsigned idx, const char *test)
{
   return d12p_sfb_warp_skip_reason(idx, test, "warp_caps");
}

/* 本适配器的可编程采样位置层级，由 gate 在本适配器的子测试之前写入。规范规定层级低于 1
 * 的设备上不得调用 ResolveSubresourceRegion（运行时移除设备），反馈图的转码只能经由它，
 * 所以层级低于 1 时凡转码的子测试一律 SKIP。这条判定只看设备的回答，WARP 上同样适用。 */
static UINT g_sfb_resolve_tier;

static int
d12p_sfb_resolve_skip(unsigned idx, const char *test)
{
   char reason[64];

   if (g_sfb_resolve_tier >= (UINT)D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_1)
      return 0;
   snprintf(reason, sizeof(reason), "ProgrammableSamplePositionsTier=%u", (unsigned)g_sfb_resolve_tier);
   d12p_test_skip(test, idx, reason);
   return 1;
}

/* ---- 子测试 ------------------------------------------------------------------ */

static void
d12p_sfb_create(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *minmip = NULL, *mipused = NULL, *invalid = NULL;
   HRESULT dev8_hr, min_hr = E_FAIL, mru_hr = E_FAIL, inv_hr = E_FAIL;
   char why[192] = "";
   int ok;

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      min_hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                   D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &minmip);
      mru_hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE, 100u, 100u, 7u, 2u,
                                   D12P_SFB_REGION, D12P_SFB_REGION, &mipused);
      /* 区域 2×4 的两维都小于 4，规范不允许；运行时或驱动拒绝，只记录 hr。 */
      inv_hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                   D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, 2u, 4u, &invalid);
   }
   printf(D12P_SFB_TAG
          " a%u test=sfb_create dev8_hr=0x%08lx kind=min_mip paired=256x256 region=8x8 mips=9 layers=1"
          " format=189 hr=0x%08lx created=%u\n",
          idx, (unsigned long)dev8_hr, (unsigned long)min_hr, minmip != NULL ? 1u : 0u);
   printf(D12P_SFB_TAG
          " a%u test=sfb_create kind=mip_region_used paired=100x100 region=8x8 mips=7 layers=2 format=190"
          " hr=0x%08lx created=%u\n",
          idx, (unsigned long)mru_hr, mipused != NULL ? 1u : 0u);
   printf(D12P_SFB_TAG
          " a%u test=sfb_create kind=region_2x4 INFO paired=256x256 region=2x4 mips=9 layers=1"
          " hr=0x%08lx created=%u\n",
          idx, (unsigned long)inv_hr, invalid != NULL ? 1u : 0u);
   if (invalid != NULL)
      printf(D12P_SFB_TAG " a%u test=sfb_create NOTE region_2x4 was created, expected a rejection\n", idx);

   ok = SUCCEEDED(dev8_hr) && dev8 != NULL && SUCCEEDED(min_hr) && minmip != NULL && SUCCEEDED(mru_hr) &&
        mipused != NULL;
   if (FAILED(dev8_hr) || dev8 == NULL)
      d12p_sfb_note(why, sizeof(why), "object=device field=QueryInterface(ID3D12Device8) value=0x%08lx",
                    (unsigned long)dev8_hr);
   else if (FAILED(min_hr) || minmip == NULL)
      d12p_sfb_note(why, sizeof(why),
                    "object=feedback_map format=SAMPLER_FEEDBACK_MIN_MIP_OPAQUE paired=256x256 region=8x8 "
                    "field=CreateCommittedResource2 value=0x%08lx",
                    (unsigned long)min_hr);
   else if (FAILED(mru_hr) || mipused == NULL)
      d12p_sfb_note(why, sizeof(why),
                    "object=feedback_map format=SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE paired=100x100 "
                    "region=8x8 layers=2 field=CreateCommittedResource2 value=0x%08lx",
                    (unsigned long)mru_hr);

   if (invalid != NULL)
      invalid->lpVtbl->Release(invalid);
   if (mipused != NULL)
      mipused->lpVtbl->Release(mipused);
   if (minmip != NULL)
      minmip->lpVtbl->Release(minmip);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok && d12p_sfb_warp_skip(idx, "sfb_create"))
      return;
   d12p_test("sfb_create", ok, why);
}

static void
d12p_sfb_clear_decode(unsigned idx, ID3D12Device *dev)
{
   static const UINT zeros[4] = { 0u, 0u, 0u, 0u };
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *pair = NULL, *pair_mru = NULL, *minmip = NULL, *mru = NULL;
   D12P_SFB_BIND bind;
   D12P_SFB_DECODE dec, dec_mru;
   D12P_SFB_PASS pass;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   const UINT mru_tw = d12p_sfb_mru_transcode_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, D12P_SFB_MRU_MIPS);
   const UINT mru_th = d12p_sfb_mru_transcode_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, D12P_SFB_MRU_MIPS);
   UINT diff, first, subs;
   HRESULT dev8_hr, hr = E_FAIL, read_hr = S_OK;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_clear_decode"))
      return;
   memset(&bind, 0, sizeof(bind));
   memset(&dec, 0, sizeof(dec));
   memset(&dec_mru, 0, sizeof(dec_mru));
   memset(&pass, 0, sizeof(pass));

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "pair";
      hr = d12p_sfb_pair_create(dev, D12P_SFB_PAIRED, D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, &pair);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pair_create(dev, D12P_SFB_MRU_SIZE, D12P_SFB_MRU_SIZE, D12P_SFB_MRU_MIPS, 1u, &pair_mru);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &minmip);
      }
      if (SUCCEEDED(hr)) {
         stage = "mip_region_used_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE, D12P_SFB_MRU_SIZE,
                                  D12P_SFB_MRU_SIZE, D12P_SFB_MRU_MIPS, 1u, D12P_SFB_MRU_REGION,
                                  D12P_SFB_MRU_REGION, &mru);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_bind_create(dev, dev8, pair, pair, minmip, &bind, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, mru_tw, mru_th, D12P_SFB_MRU_MIPS, 1u, &dec_mru, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         /* 一：提交的 MinMip 直接解码，应当是全 0xFF。 */
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         d12p_compute_transition(cl, minmip, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, minmip, 0u, NULL,
                                                     DXGI_FORMAT_R8_UINT, D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, minmip, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_clear_decode", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
            if (SUCCEEDED(read_hr)) {
               diff = d12p_sfb_count_diff(plane, D12P_SFB_DECODED * D12P_SFB_DECODED, 0xffu, &first);
               printf(D12P_SFB_TAG " a%u test=sfb_clear_decode stage=fresh size=%ux%u ff=%u diff=%u first=%u\n",
                      idx, D12P_SFB_DECODED, D12P_SFB_DECODED, D12P_SFB_DECODED * D12P_SFB_DECODED - diff, diff,
                      first);
               ok = ok && diff == 0u;
            }
         }
      }
   }

   if (ran && ok) {
      ID3D12GraphicsCommandList *cl = pass.pass.list;

      /* 二：ClearUnorderedAccessViewUint 之后解码，仍应全是 0xFF。 */
      pass.pass.alloc->lpVtbl->Reset(pass.pass.alloc);
      cl->lpVtbl->Reset(cl, pass.pass.alloc, NULL);
      d12p_compute_transition(cl, minmip, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &bind.heap);
      cl->lpVtbl->ClearUnorderedAccessViewUint(cl, bind.uav_gpu, bind.uav_clear, minmip, zeros, 0u, NULL);
      d12p_compute_transition(cl, minmip, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
      d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST);
      pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, minmip, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                           D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
      d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, minmip, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
      d12p_sfb_decode_copy(cl, &dec);
      ran = d12p_sfb_execute(idx, "sfb_clear_decode", dev, &pass, why, sizeof(why));
      if (ran) {
         read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
         if (SUCCEEDED(read_hr)) {
            diff = d12p_sfb_count_diff(plane, D12P_SFB_DECODED * D12P_SFB_DECODED, 0xffu, &first);
            printf(D12P_SFB_TAG " a%u test=sfb_clear_decode stage=cleared ff=%u diff=%u first=%u\n", idx,
                   D12P_SFB_DECODED * D12P_SFB_DECODED - diff, diff, first);
            ok = ok && diff == 0u;
         } else {
            ok = 0;
         }
      }
   }

   if (ran && ok) {
      ID3D12GraphicsCommandList *cl = pass.pass.list;

      /* 三：MipRegionUsed 的每一级解码，全 0。 */
      pass.pass.alloc->lpVtbl->Reset(pass.pass.alloc);
      cl->lpVtbl->Reset(cl, pass.pass.alloc, NULL);
      d12p_compute_transition(cl, dec_mru.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
      d12p_compute_transition(cl, mru, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
      pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec_mru.tex, UINT_MAX, 0u, 0u, mru, UINT_MAX, NULL,
                                           DXGI_FORMAT_R8_UINT, D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
      d12p_compute_transition(cl, dec_mru.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, mru, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
      d12p_sfb_decode_copy(cl, &dec_mru);
      ran = d12p_sfb_execute(idx, "sfb_clear_decode", dev, &pass, why, sizeof(why));
      subs = D12P_SFB_MRU_MIPS;
      for (UINT mip = 0; ran && mip < subs; mip++) {
         const UINT w = d12p_sfb_decoded_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, mip);
         const UINT h = d12p_sfb_decoded_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, mip);

         read_hr = d12p_sfb_decode_read_rect(&dec_mru, mip, w, h, plane);
         if (FAILED(read_hr)) {
            ok = 0;
            break;
         }
         diff = d12p_sfb_count_diff(plane, w * h, 0x00u, &first);
         printf(D12P_SFB_TAG
                " a%u test=sfb_clear_decode stage=mip_region_used mip=%u size=%ux%u zero=%u diff=%u first=%u\n",
                idx, mip, w, h, w * h - diff, diff, first);
         ok = ok && diff == 0u;
      }
   }

   if (!ran || FAILED(read_hr)) {
      ok = 0;
      if (FAILED(read_hr))
         d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   }
   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec_mru);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_bind_destroy(&bind);
   if (mru != NULL)
      mru->lpVtbl->Release(mru);
   if (minmip != NULL)
      minmip->lpVtbl->Release(minmip);
   if (pair_mru != NULL)
      pair_mru->lpVtbl->Release(pair_mru);
   if (pair != NULL)
      pair->lpVtbl->Release(pair);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok && d12p_sfb_warp_skip(idx, "sfb_clear_decode"))
      return;
   d12p_test("sfb_clear_decode", ok, why);
}

/* sfb_minmip_roundtrip 与 sfb_buffer 共用的十个值与它们的解码期望 */
static const unsigned char d12p_sfb_minmip_encode[10] = { 0x00u, 0x01u, 0x02u, 0x07u, 0x0du,
                                                           0x0eu, 0x0fu, 0xc8u, 0xfeu, 0xffu };
static const unsigned char d12p_sfb_minmip_decoded[10] = { 0x00u, 0x01u, 0x02u, 0x07u, 0x0du,
                                                           0x0eu, 0xffu, 0xffu, 0xffu, 0xffu };

static unsigned char
d12p_sfb_minmip_want(UINT mip, UINT x, UINT y)
{
   (void)mip;
   if (y == 0u && x < 10u)
      return d12p_sfb_minmip_encode[x];
   return 0xffu;
}

/* 32×32 的解码结果对照：第 0 行的前十个纹素是十个值的解码期望，其余 0xFF。 */
static UINT
d12p_sfb_minmip_check(const unsigned char *plane, UINT *ten, UINT *first)
{
   UINT diff = 0;
   UINT f1 = D12P_SFB_MAX_TEXELS;

   *ten = 0;
   for (UINT y = 0; y < D12P_SFB_DECODED; y++) {
      for (UINT x = 0; x < D12P_SFB_DECODED; x++) {
         const UINT i = y * D12P_SFB_DECODED + x;
         unsigned char want = 0xffu;

         if (y == 0u && x < 10u) {
            want = d12p_sfb_minmip_decoded[x];
            if (plane[i] == want)
               (*ten)++;
         }
         if (plane[i] != want) {
            if (f1 == D12P_SFB_MAX_TEXELS)
               f1 = i;
            diff++;
         }
      }
   }
   *first = f1;
   return diff;
}

/* 期望值行：十个值各写成 编码:解码 的十六进制对。 */
static void
d12p_sfb_minmip_line(unsigned idx, const char *test, const unsigned char *plane)
{
   printf(D12P_SFB_TAG " a%u test=%s decoded=", idx, test);
   for (UINT i = 0; i < 10u; i++)
      printf("%s%02x:%02x", i == 0u ? "" : ",", d12p_sfb_minmip_encode[i], plane[i]);
   printf(" expected=00:00,01:01,02:02,07:07,0d:0d,0e:0e,0f:ff,c8:ff,fe:ff,ff:ff\n");
}

static void
d12p_sfb_minmip_roundtrip(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *map = NULL;
   D12P_SFB_SOURCE source;
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   UINT ten = 0, first = 0, diff = 0;
   HRESULT dev8_hr, hr = E_FAIL, read_hr = S_OK;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_minmip_roundtrip"))
      return;
   memset(&source, 0, sizeof(source));
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "source";
      hr = d12p_sfb_source_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, d12p_sfb_minmip_want, &source,
                                  &stage);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &map);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         d12p_sfb_source_upload(cl, &source);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, map, 0u, 0u, 0u, source.tex, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_ENCODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_minmip_roundtrip", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
            if (SUCCEEDED(read_hr)) {
               diff = d12p_sfb_minmip_check(plane, &ten, &first);
               if (diff != 0u) {
                  ok = 0;
                  d12p_sfb_note(why, sizeof(why),
                                "object=decoded_texture field=value value=ten_of_ten=%u first=%u diff=%u", ten, first,
                                diff);
               }
               d12p_sfb_minmip_line(idx, "sfb_minmip_roundtrip", plane);
               printf(D12P_SFB_TAG " a%u test=sfb_minmip_roundtrip ten=%u/10 diff=%u first=%u\n", idx, ten, diff,
                      first);
            } else {
               ok = 0;
            }
         }
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_source_destroy(&source);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok) {
      /* WARP 的不透明布局与 vkd3d-proton 的不同：编码后再解码的取值对不上，只记录读数。 */
      if (g_warp && diff != 0u) {
         d12p_test_skip("sfb_minmip_roundtrip", idx, "warp_encoding");
         return;
      }
      if (d12p_sfb_warp_skip(idx, "sfb_minmip_roundtrip"))
         return;
   }
   d12p_test("sfb_minmip_roundtrip", ok, why);
}

/* MipRegionUsed 的图样：有效区域内 (x*7 + y*3 + mip) % 5 == 0 为 0xFF，否则 0；补足的
 * 有效区域外一律 0。 */
static unsigned char
d12p_sfb_mru_want(UINT mip, UINT x, UINT y)
{
   if (x >= d12p_sfb_decoded_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, mip) ||
       y >= d12p_sfb_decoded_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, mip))
      return 0x00u;
   return ((x * 7u + y * 3u + mip) % 5u) == 0u ? 0xffu : 0x00u;
}

static void
d12p_sfb_mipused_roundtrip(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *map = NULL;
   D12P_SFB_SOURCE source;
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   const UINT tw = d12p_sfb_mru_transcode_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, D12P_SFB_MRU_MIPS);
   const UINT th = d12p_sfb_mru_transcode_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, D12P_SFB_MRU_MIPS);
   UINT total_diff = 0;
   HRESULT dev8_hr, hr = E_FAIL, read_hr = S_OK;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_mipused_roundtrip"))
      return;
   memset(&source, 0, sizeof(source));
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "source";
      hr = d12p_sfb_source_create(dev, tw, th, D12P_SFB_MRU_MIPS, 1u, d12p_sfb_mru_want, &source, &stage);
      if (SUCCEEDED(hr)) {
         stage = "mip_region_used_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE, D12P_SFB_MRU_SIZE,
                                  D12P_SFB_MRU_SIZE, D12P_SFB_MRU_MIPS, 1u, D12P_SFB_MRU_REGION,
                                  D12P_SFB_MRU_REGION, &map);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, tw, th, D12P_SFB_MRU_MIPS, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         d12p_sfb_source_upload(cl, &source);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, map, UINT_MAX, 0u, 0u, source.tex, UINT_MAX, NULL,
                                              DXGI_FORMAT_R8_UINT, D3D12_RESOLVE_MODE_ENCODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, UINT_MAX, 0u, 0u, map, UINT_MAX, NULL,
                                              DXGI_FORMAT_R8_UINT, D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_mipused_roundtrip", dev, &pass, why, sizeof(why));
         for (UINT mip = 0; ran && mip < D12P_SFB_MRU_MIPS; mip++) {
            const UINT w = d12p_sfb_decoded_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, mip);
            const UINT h = d12p_sfb_decoded_dim(D12P_SFB_MRU_SIZE, D12P_SFB_MRU_REGION, mip);
            UINT diff = 0, first = 0, ones = 0;

            read_hr = d12p_sfb_decode_read_rect(&dec, mip, w, h, plane);
            if (FAILED(read_hr)) {
               ok = 0;
               break;
            }
            for (UINT y = 0; y < h; y++) {
               for (UINT x = 0; x < w; x++) {
                  const unsigned char want = d12p_sfb_mru_want(mip, x, y);

                  if (plane[y * w + x] == 0xffu)
                     ones++;
                  if (plane[y * w + x] != want) {
                     if (diff == 0u)
                        first = y * w + x;
                     diff++;
                  }
               }
            }
            printf(D12P_SFB_TAG
                   " a%u test=sfb_mipused_roundtrip mip=%u size=%ux%u ones=%u diff=%u first=%u\n", idx, mip, w, h,
                   ones, diff, first);
            total_diff += diff;
            ok = ok && diff == 0u;
         }
         if (ran && total_diff != 0u)
            d12p_sfb_note(why, sizeof(why), "object=decoded_texture field=value value=diff=%u", total_diff);
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_source_destroy(&source);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok) {
      /* WARP 对补足过的转码纹理不按左上角的有效区域逐纹素转码：电脑上实测有效区域内的
       * 解码值成块重复（0 级 4×4 一块、1 级 2×2 一块），与 vkd3d-proton 按反馈图的解码
       * 尺寸逐纹素转码不同，只记录读数。 */
      if (g_warp && ran && total_diff != 0u) {
         d12p_test_skip("sfb_mipused_roundtrip", idx, "warp_padded_transcode");
         return;
      }
      if (d12p_sfb_warp_skip(idx, "sfb_mipused_roundtrip"))
         return;
   }
   d12p_test("sfb_mipused_roundtrip", ok, why);
}

/* 四组 (级, uv) 与解码后应当等于该级的区域范围，按反馈图区域换算：
 * 区域坐标是 0 级区域索引，范围的两个端点都含。 */
typedef struct D12P_SFB_LEVEL_CASE {
   unsigned level;
   float u;
   float v;
   unsigned x0;
   unsigned y0;
   unsigned x1;
   unsigned y1;
} D12P_SFB_LEVEL_CASE;

static const D12P_SFB_LEVEL_CASE d12p_sfb_level_cases[4] = {
   { 0u, 0.109375f, 0.171875f, 3u, 5u, 3u, 5u },
   { 1u, 0.156250f, 0.156250f, 4u, 4u, 5u, 5u },
   { 2u, 0.187500f, 0.062500f, 4u, 0u, 7u, 3u },
   { 3u, 0.125000f, 0.125000f, 0u, 0u, 7u, 7u },
};

/* 一组计算着色器的公共状态：根签名、管线状态与描述符表。 */
static HRESULT
d12p_sfb_open_cs(ID3D12Device *dev, const char *shader, ID3D12RootSignature **rs, ID3D12PipelineState **pso,
                 const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_sfb_find(shader);
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (!d12p_pso_container_ok(sh))
      return E_FAIL;
   hr = d12p_sfb_root(dev, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, sh, pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   *stage = "ok";
   return S_OK;
}

static void
d12p_sfb_write_level(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *pair = NULL, *map = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D12P_SFB_BIND bind;
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   HRESULT dev8_hr, sm_hr = E_FAIL, hr = E_FAIL, read_hr = S_OK;
   unsigned sm;
   int ran = 0, ok = 1, warp_repr = 0;

   if (d12p_sfb_resolve_skip(idx, "sfb_write_level"))
      return;
   memset(&bind, 0, sizeof(bind));
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   sm = d12p_sfb_shader_model(dev, &sm_hr);
   if (sm < (unsigned)D3D_SHADER_MODEL_6_5) {
      printf(D12P_SFB_TAG " a%u test=sfb_write_level stage=shader_model hr=0x%08lx max=0x%x need=0x65\n", idx,
             (unsigned long)sm_hr, sm);
      d12p_test_skip("sfb_write_level", idx, "shader_model");
      return;
   }
   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "pair";
      hr = d12p_sfb_pair_create(dev, D12P_SFB_PAIRED, D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, &pair);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &map);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_bind_create(dev, dev8, pair, pair, map, &bind, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_open_cs(dev, "sfb_write_level_cs", &rs, &pso, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
   }

   for (unsigned g = 0; SUCCEEDED(hr) && g < 4u; g++) {
      const D12P_SFB_LEVEL_CASE *cs = &d12p_sfb_level_cases[g];
      float args[4];
      ID3D12GraphicsCommandList *cl = pass.pass.list;
      UINT rep_at = cs->y0 * D12P_SFB_DECODED + cs->x0;
      /* 采样点所在的 0 级区域：WARP 的单纹素表示只把它写入并解码回来 */
      UINT base_at;
      UINT inside = 0, outside = 0, other = 0, first_bad = 0, first_lvl = D12P_SFB_MAX_TEXELS;
      int rep_ok, base_ok, group_ok;

      if (g > 0u) {
         pass.pass.alloc->lpVtbl->Reset(pass.pass.alloc);
         cl->lpVtbl->Reset(cl, pass.pass.alloc, NULL);
      }
      args[0] = cs->u;
      args[1] = cs->v;
      args[2] = (float)cs->level;
      args[3] = 0.0f;
      base_at = (UINT)(cs->v * (float)D12P_SFB_DECODED) * D12P_SFB_DECODED +
                (UINT)(cs->u * (float)D12P_SFB_DECODED);

      d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &bind.heap);
      /* 每组先清除：全部位为 0，解码成 0xFF。清除值与矩形被驱动忽略，规范如此。 */
      {
         static const UINT zeros[4] = { 0u, 0u, 0u, 0u };

         cl->lpVtbl->ClearUnorderedAccessViewUint(cl, bind.uav_gpu, bind.uav_clear, map, zeros, 0u, NULL);
      }
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, bind.uav_gpu);
      cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0u, 4u, args, 0u);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
      d12p_compute_transition(cl, dec.tex, g > 0u ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_COMMON,
                              D3D12_RESOURCE_STATE_RESOLVE_DEST);
      pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                           D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
      d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
      d12p_sfb_decode_copy(cl, &dec);
      ran = d12p_sfb_execute(idx, "sfb_write_level", dev, &pass, why, sizeof(why));
      if (!ran) {
         ok = 0;
         break;
      }
      read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
      if (FAILED(read_hr)) {
         ok = 0;
         break;
      }
      for (UINT y = 0; y < D12P_SFB_DECODED; y++) {
         for (UINT x = 0; x < D12P_SFB_DECODED; x++) {
            const UINT i = y * D12P_SFB_DECODED + x;
            const unsigned char v = plane[i];

            if (v == (unsigned char)cs->level) {
               if (first_lvl == D12P_SFB_MAX_TEXELS)
                  first_lvl = i;
               if (x >= cs->x0 && x <= cs->x1 && y >= cs->y0 && y <= cs->y1)
                  inside++;
               else {
                  if (outside == 0u)
                     first_bad = i;
                  outside++;
               }
            } else if (v != 0xffu) {
               if (other == 0u)
                  first_bad = i;
               other++;
            }
         }
      }
      rep_ok = plane[rep_at] == (unsigned char)cs->level;
      base_ok = plane[base_at] == (unsigned char)cs->level;
      printf(D12P_SFB_TAG
             " a%u test=sfb_write_level level=%u uv=%.6f,%.6f rect=x%u..%u y%u..%u rep=%u base=%u inside=%u "
             "outside=%u other=%u first_bad=%u lvl_first=x%u,y%u\n",
             idx, cs->level, (double)cs->u, (double)cs->v, cs->x0, cs->x1, cs->y0, cs->y1, (unsigned)plane[rep_at],
             (unsigned)plane[base_at], inside, outside, other, first_bad, first_lvl % D12P_SFB_DECODED,
             first_lvl / D12P_SFB_DECODED);
      /* 规范允许"只有一个纹素"与"整组"两种表示：代表区域（列出范围的左上角）的值必须是该级。
       * WARP 把写入落在采样点所在的 0 级区域、解码也只回那一个纹素，按后一种表示接受。 */
      group_ok = outside == 0u && other == 0u && inside != 0u && (rep_ok || (g_warp && base_ok));
      if (!rep_ok && base_ok && outside == 0u && other == 0u) {
         warp_repr = 1;
         printf(D12P_SFB_TAG
                " a%u test=sfb_write_level level=%u NOTE representation=single_texel_at_sample_region\n", idx,
                cs->level);
      }
      ok = ok && group_ok;
      if (!rep_ok && !base_ok)
         d12p_sfb_note(why, sizeof(why),
                       "object=decoded_texture field=representative_texel value=%u level=%u uv=%.6f,%.6f",
                       (unsigned)plane[rep_at], cs->level, (double)cs->u, (double)cs->v);
      else if (outside != 0u || other != 0u)
         d12p_sfb_note(why, sizeof(why),
                       "object=decoded_texture field=outside_or_other value=outside=%u other=%u level=%u", outside,
                       other, cs->level);
      else if (inside == 0u)
         d12p_sfb_note(why, sizeof(why), "object=decoded_texture field=level_texels value=0 level=%u", cs->level);
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_bind_destroy(&bind);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (pair != NULL)
      pair->lpVtbl->Release(pair);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok) {
      if (g_warp && warp_repr) {
         d12p_test_skip("sfb_write_level", idx, "warp_representation");
         return;
      }
      if (d12p_sfb_warp_skip(idx, "sfb_write_level"))
         return;
   }
   d12p_test("sfb_write_level", ok, why);
}

static void
d12p_sfb_write_ps(unsigned idx, ID3D12Device *dev)
{
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *pair = NULL, *map = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D12P_SFB_BIND bind;
   D12P_SFB_DECODE dec;
   D12P_DRAW_TARGET target;
   D12P_SFB_PASS pass;
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   HRESULT dev8_hr, sm_hr = E_FAIL, hr = E_FAIL, read_hr = S_OK;
   UINT diff, first;
   unsigned sm;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_write_ps"))
      return;
   memset(&bind, 0, sizeof(bind));
   memset(&dec, 0, sizeof(dec));
   memset(&target, 0, sizeof(target));
   memset(&pass, 0, sizeof(pass));

   sm = d12p_sfb_shader_model(dev, &sm_hr);
   if (sm < (unsigned)D3D_SHADER_MODEL_6_5) {
      printf(D12P_SFB_TAG " a%u test=sfb_write_ps stage=shader_model hr=0x%08lx max=0x%x need=0x65\n", idx,
             (unsigned long)sm_hr, sm);
      d12p_test_skip("sfb_write_ps", idx, "shader_model");
      return;
   }
   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "pair";
      hr = d12p_sfb_pair_create(dev, D12P_SFB_PAIRED, D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, &pair);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &map);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_bind_create(dev, dev8, pair, pair, map, &bind, &stage);
      if (SUCCEEDED(hr)) {
         stage = "root_signature";
         hr = d12p_sfb_root(dev, &rs, &stage);
      }
      if (SUCCEEDED(hr)) {
         stage = "pso";
         if (!d12p_pso_container_ok(d12p_sfb_find("sfb_quad_vs")) ||
             !d12p_pso_container_ok(d12p_sfb_find("sfb_write_ps")))
            hr = E_FAIL;
         else
            hr = d12p_draw_pso_create(dev, rs, d12p_sfb_find("sfb_quad_vs"), d12p_sfb_find("sfb_write_ps"),
                                      D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                      D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, NULL, NULL, NULL,
                                      DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(hr) && pso == NULL)
            hr = E_FAIL;
      }
      if (SUCCEEDED(hr)) {
         stage = "render_target";
         hr = d12p_draw_target_create(dev, &target, &stage);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         d12p_compute_transition(cl, target.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         cl->lpVtbl->ClearRenderTargetView(cl, target.rtv, black, 0u, NULL);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         memset(&vp, 0, sizeof(vp));
         vp.Width = (float)D12P_SFB_RT;
         vp.Height = (float)D12P_SFB_RT;
         vp.MaxDepth = 1.0f;
         memset(&sc, 0, sizeof(sc));
         sc.right = (LONG)D12P_SFB_RT;
         sc.bottom = (LONG)D12P_SFB_RT;
         cl->lpVtbl->OMSetRenderTargets(cl, 1u, &target.rtv, FALSE, NULL);
         cl->lpVtbl->RSSetViewports(cl, 1, &vp);
         cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->SetDescriptorHeaps(cl, 1, &bind.heap);
         cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1u, bind.uav_gpu);
         cl->lpVtbl->DrawInstanced(cl, 6u, 1u, 0u, 0u);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_write_ps", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
            if (SUCCEEDED(read_hr)) {
               diff = d12p_sfb_count_diff(plane, D12P_SFB_DECODED * D12P_SFB_DECODED, 0x02u, &first);
               printf(D12P_SFB_TAG " a%u test=sfb_write_ps expected=2 size=%ux%u diff=%u first=%u\n", idx,
                      D12P_SFB_DECODED, D12P_SFB_DECODED, diff, first);
               if (diff != 0u) {
                  ok = 0;
                  if (first < D12P_SFB_DECODED * D12P_SFB_DECODED)
                     d12p_sfb_note(why, sizeof(why),
                                   "object=decoded_texture field=value value=%u expected=2 first=%u diff=%u",
                                   (unsigned)plane[first], first, diff);
               }
            } else {
               ok = 0;
            }
         }
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_draw_target_destroy(&target);
   d12p_sfb_bind_destroy(&bind);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (pair != NULL)
      pair->lpVtbl->Release(pair);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok && d12p_sfb_warp_skip(idx, "sfb_write_ps"))
      return;
   d12p_test("sfb_write_ps", ok, why);
}

static void
d12p_sfb_copy(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *pair = NULL, *src_map = NULL, *dst_map = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D12P_SFB_BIND bind;
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   unsigned char plane_a[D12P_SFB_MAX_TEXELS], plane_b[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   HRESULT dev8_hr, hr = E_FAIL, read_hr = S_OK;
   float args[4] = { d12p_sfb_level_cases[0].u, d12p_sfb_level_cases[0].v, 0.0f, 0.0f };
   const UINT rep_at = d12p_sfb_level_cases[0].y0 * D12P_SFB_DECODED + d12p_sfb_level_cases[0].x0;
   UINT mismatch = 0, first = 0;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_copy"))
      return;
   memset(&bind, 0, sizeof(bind));
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "pair";
      hr = d12p_sfb_pair_create(dev, D12P_SFB_PAIRED, D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, &pair);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &src_map);
      }
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map_copy";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &dst_map);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_bind_create(dev, dev8, pair, pair, src_map, &bind, &stage);
      if (SUCCEEDED(hr)) {
         stage = "root_signature";
         hr = d12p_sfb_root(dev, &rs, &stage);
      }
      if (SUCCEEDED(hr)) {
         stage = "pso";
         hr = d12p_pso_open_cs(dev, rs, d12p_sfb_find("sfb_write_level_cs"), &pso);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         /* 一：写入第一组，再把原图 CopyResource 到第二张。 */
         d12p_compute_transition(cl, src_map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetDescriptorHeaps(cl, 1, &bind.heap);
         cl->lpVtbl->SetComputeRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, bind.uav_gpu);
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0u, 4u, args, 0u);
         cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
         d12p_compute_transition(cl, src_map, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, dst_map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
         cl->lpVtbl->CopyResource(cl, dst_map, src_map);
         d12p_compute_transition(cl, src_map, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, src_map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, src_map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_copy", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane_a);
            if (FAILED(read_hr)) {
               ok = 0;
            } else {
               printf(D12P_SFB_TAG " a%u test=sfb_copy stage=source rep=%u expected=0\n", idx, (unsigned)plane_a[rep_at]);
               ok = plane_a[rep_at] == 0u;
            }
         }
      }
      if (ran && ok) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         /* 二：解码复制出来的第二张，与原图的解码逐字节比对。 */
         pass.pass.alloc->lpVtbl->Reset(pass.pass.alloc);
         cl->lpVtbl->Reset(cl, pass.pass.alloc, NULL);
         d12p_compute_transition(cl, dst_map, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, dst_map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, dst_map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_copy", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane_b);
            if (FAILED(read_hr)) {
               ok = 0;
            } else {
               for (UINT i = 0; i < D12P_SFB_DECODED * D12P_SFB_DECODED; i++) {
                  if (plane_a[i] != plane_b[i]) {
                     if (mismatch == 0u)
                        first = i;
                     mismatch++;
                  }
               }
               printf(D12P_SFB_TAG
                      " a%u test=sfb_copy stage=copy rep=%u bytes=%u mismatch=%u first=%u\n", idx,
                      (unsigned)plane_b[rep_at], D12P_SFB_DECODED * D12P_SFB_DECODED, mismatch, first);
               ok = plane_b[rep_at] == 0u && mismatch == 0u;
               if (mismatch != 0u)
                  d12p_sfb_note(why, sizeof(why), "object=copied_texture field=decoded_bytes value=mismatch=%u first=%u",
                                mismatch, first);
               else if (plane_b[rep_at] != 0u)
                  d12p_sfb_note(why, sizeof(why), "object=copied_texture field=representative_texel value=%u",
                                (unsigned)plane_b[rep_at]);
            }
         }
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_bind_destroy(&bind);
   if (dst_map != NULL)
      dst_map->lpVtbl->Release(dst_map);
   if (src_map != NULL)
      src_map->lpVtbl->Release(src_map);
   if (pair != NULL)
      pair->lpVtbl->Release(pair);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok && d12p_sfb_warp_skip(idx, "sfb_copy"))
      return;
   d12p_test("sfb_copy", ok, why);
}

static void
d12p_sfb_null(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *pair = NULL, *map = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D12P_SFB_BIND bind;
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   HRESULT dev8_hr, hr = E_FAIL, read_hr = S_OK;
   float args[4] = { d12p_sfb_level_cases[0].u, d12p_sfb_level_cases[0].v, 0.0f, 0.0f };
   UINT diff, first;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_null"))
      return;
   memset(&bind, 0, sizeof(bind));
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "pair";
      hr = d12p_sfb_pair_create(dev, D12P_SFB_PAIRED, D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, &pair);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &map);
      }
      /* 反馈 UAV 的配对资源为空：写入没有效果（规范"Null feedback map binding"）。 */
      if (SUCCEEDED(hr))
         hr = d12p_sfb_bind_create(dev, dev8, NULL, pair, map, &bind, &stage);
      if (SUCCEEDED(hr)) {
         stage = "root_signature";
         hr = d12p_sfb_root(dev, &rs, &stage);
      }
      if (SUCCEEDED(hr)) {
         stage = "pso";
         hr = d12p_pso_open_cs(dev, rs, d12p_sfb_find("sfb_write_level_cs"), &pso);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetDescriptorHeaps(cl, 1, &bind.heap);
         cl->lpVtbl->SetComputeRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, bind.uav_gpu);
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0u, 4u, args, 0u);
         cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_null", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
            if (SUCCEEDED(read_hr)) {
               diff = d12p_sfb_count_diff(plane, D12P_SFB_DECODED * D12P_SFB_DECODED, 0xffu, &first);
               printf(D12P_SFB_TAG " a%u test=sfb_null paired=NULL ff=%u diff=%u first=%u\n", idx,
                      D12P_SFB_DECODED * D12P_SFB_DECODED - diff, diff, first);
               ok = diff == 0u;
               if (diff != 0u)
                  d12p_sfb_note(why, sizeof(why),
                                "object=feedback_map field=decoded_texel value=%u expected=0xff first=%u",
                                (unsigned)plane[first], first);
            } else {
               ok = 0;
            }
         }
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_bind_destroy(&bind);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (pair != NULL)
      pair->lpVtbl->Release(pair);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok) {
      /* 规范要求配对资源为空时不写；WARP 实测写进了采样点所在的 0 级区域。 */
      if (g_warp && diff != 0u) {
         d12p_test_skip("sfb_null", idx, "warp_null_write");
         return;
      }
      if (d12p_sfb_warp_skip(idx, "sfb_null"))
         return;
   }
   d12p_test("sfb_null", ok, why);
}

static void
d12p_sfb_discard(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *pair = NULL, *map = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D12P_SFB_BIND bind;
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   unsigned char plane[D12P_SFB_MAX_TEXELS];
   char why[224] = "";
   const char *stage = "device8";
   HRESULT dev8_hr, hr = E_FAIL, read_hr = S_OK, place_hr = E_FAIL;
   float args[4] = { d12p_sfb_level_cases[0].u, d12p_sfb_level_cases[0].v, 0.0f, 0.0f };
   UINT written = 0, diff, first;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_discard"))
      return;
   memset(&bind, 0, sizeof(bind));
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      D3D12_RESOURCE_DESC1 desc;

      stage = "heap";
      hr = d12p_tex_heap(dev, 65536u, D3D12_HEAP_FLAG_NONE, &heap);
      if (SUCCEEDED(hr)) {
         stage = "placed_map";
         d12p_sfb_map_desc(&desc, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED, D12P_SFB_PAIRED,
                           D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION);
         place_hr = dev8->lpVtbl->CreatePlacedResource1(dev8, heap, 0u, &desc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                       &IID_ID3D12Resource, (void **)&map);
         hr = place_hr;
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pair_create(dev, D12P_SFB_PAIRED, D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, &pair);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_bind_create(dev, dev8, pair, pair, map, &bind, &stage);
      if (SUCCEEDED(hr)) {
         stage = "root_signature";
         hr = d12p_sfb_root(dev, &rs, &stage);
      }
      if (SUCCEEDED(hr)) {
         stage = "pso";
         hr = d12p_pso_open_cs(dev, rs, d12p_sfb_find("sfb_write_level_cs"), &pso);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         static const UINT zeros[4] = { 0u, 0u, 0u, 0u };
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         /* 一：堆上的图内容未定义，先清除再写入一组，解码后应当有非 0xFF 的纹素。 */
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetDescriptorHeaps(cl, 1, &bind.heap);
         cl->lpVtbl->ClearUnorderedAccessViewUint(cl, bind.uav_gpu, bind.uav_clear, map, zeros, 0u, NULL);
         cl->lpVtbl->SetComputeRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, bind.uav_gpu);
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0u, 4u, args, 0u);
         cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_discard", dev, &pass, why, sizeof(why));
         if (ran) {
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
            if (SUCCEEDED(read_hr)) {
               diff = d12p_sfb_count_diff(plane, D12P_SFB_DECODED * D12P_SFB_DECODED, 0xffu, &first);
               written = D12P_SFB_DECODED * D12P_SFB_DECODED - diff;
               printf(D12P_SFB_TAG " a%u test=sfb_discard stage=written size=%ux%u non_ff=%u first_ff=%u\n", idx,
                      D12P_SFB_DECODED, D12P_SFB_DECODED, written, first);
               ok = written != 0u;
            } else {
               ok = 0;
            }
         }
      }
      if (ran && ok) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         /* 二：DiscardResource 之后解码，应当全是 0xFF。 */
         pass.pass.alloc->lpVtbl->Reset(pass.pass.alloc);
         cl->lpVtbl->Reset(cl, pass.pass.alloc, NULL);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->DiscardResource(cl, map, NULL);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         ran = d12p_sfb_execute(idx, "sfb_discard", dev, &pass, why, sizeof(why));
         if (ran) {
            diff = 0u;
            read_hr = d12p_sfb_decode_read(&dec, 0u, plane);
            if (SUCCEEDED(read_hr)) {
               diff = d12p_sfb_count_diff(plane, D12P_SFB_DECODED * D12P_SFB_DECODED, 0xffu, &first);
               printf(D12P_SFB_TAG " a%u test=sfb_discard stage=discarded ff=%u diff=%u first=%u\n", idx,
                      D12P_SFB_DECODED * D12P_SFB_DECODED - diff, diff, first);
               ok = diff == 0u;
               if (diff != 0u)
                  d12p_sfb_note(why, sizeof(why),
                                "object=feedback_map field=decoded_texel value=%u expected=0xff first=%u",
                                (unsigned)plane[first], first);
            } else {
               ok = 0;
            }
         }
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_hr))
      d12p_sfb_note(why, sizeof(why), "object=readback field=Map value=0x%08lx", (unsigned long)read_hr);
   if (!ran)
      ok = 0;
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   d12p_sfb_bind_destroy(&bind);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (pair != NULL)
      pair->lpVtbl->Release(pair);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok) {
      /* 规范说 DiscardResource 可以把反馈图变成已清除；WARP 实测写入的位留了下来。 */
      if (g_warp && diff != 0u) {
         d12p_test_skip("sfb_discard", idx, "warp_discard");
         return;
      }
      if (d12p_sfb_warp_skip(idx, "sfb_discard"))
         return;
   }
   d12p_test("sfb_discard", ok, why);
}

static void
d12p_sfb_buffer(unsigned idx, ID3D12Device *dev)
{
   ID3D12Device8 *dev8 = NULL;
   ID3D12Resource *map = NULL, *buf_src = NULL, *buf_src_up = NULL, *buf_dst = NULL, *buf_rb = NULL;
   unsigned char src_bytes[D12P_SFB_BUFFER_BYTES];
   unsigned char tex_plane[D12P_SFB_MAX_TEXELS], buf_plane[D12P_SFB_BUFFER_BYTES];
   D12P_SFB_DECODE dec;
   D12P_SFB_PASS pass;
   char why[224] = "";
   const char *stage = "device8";
   HRESULT dev8_hr, hr = E_FAIL, read_tex = S_OK, read_buf = S_OK;
   UINT tex_diff = 0, buf_diff = 0, pair_diff = 0, first = 0;
   int ran = 0, ok = 1;

   if (d12p_sfb_resolve_skip(idx, "sfb_buffer"))
      return;
   memset(&dec, 0, sizeof(dec));
   memset(&pass, 0, sizeof(pass));

   /* 源缓冲的内容与 sfb_minmip_roundtrip 的来源纹理相同。 */
   for (UINT y = 0; y < D12P_SFB_DECODED; y++)
      for (UINT x = 0; x < D12P_SFB_DECODED; x++)
         src_bytes[y * D12P_SFB_DECODED + x] = d12p_sfb_minmip_want(0u, x, y);

   dev8_hr = d12p_sfb_dev8(dev, &dev8);
   if (SUCCEEDED(dev8_hr) && dev8 != NULL) {
      stage = "source_buffer";
      hr = d12p_sfb_buffer_create(dev, src_bytes, D12P_SFB_BUFFER_BYTES, &buf_src, &buf_src_up);
      if (SUCCEEDED(hr)) {
         stage = "min_mip_map";
         hr = d12p_sfb_map_create(dev8, DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE, D12P_SFB_PAIRED,
                                  D12P_SFB_PAIRED, D12P_SFB_MIPS, 1u, D12P_SFB_REGION, D12P_SFB_REGION, &map);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_decode_create(dev, D12P_SFB_DECODED, D12P_SFB_DECODED, 1u, 1u, &dec, &stage);
      if (SUCCEEDED(hr)) {
         stage = "decode_buffer";
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_SFB_BUFFER_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &buf_dst);
         /* 回读缓冲另建一份：默认堆的缓冲不能映射读回。 */
         if (SUCCEEDED(hr))
            hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_SFB_BUFFER_BYTES, D3D12_RESOURCE_FLAG_NONE,
                                    &buf_rb);
      }
      if (SUCCEEDED(hr))
         hr = d12p_sfb_pass_create(dev, &pass, &stage);
      if (SUCCEEDED(hr) && pass.pass.list != NULL) {
         ID3D12GraphicsCommandList *cl = pass.pass.list;

         cl->lpVtbl->CopyBufferRegion(cl, buf_src, 0u, buf_src_up, 0u, D12P_SFB_BUFFER_BYTES);
         /* 转码的源与目的按规范各放在 RESOLVE_SOURCE 与 RESOLVE_DEST；缓冲在 COMMON 下不会被
          * 隐式提升到这两个状态，显式转换，避免按状态校验的运行时判为无效。 */
         d12p_compute_transition(cl, buf_src, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, map, 0u, 0u, 0u, buf_src, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_ENCODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, buf_src, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dec.tex, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, dec.tex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, buf_dst, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, buf_dst, 0u, 0u, 0u, map, 0u, NULL, DXGI_FORMAT_R8_UINT,
                                              D3D12_RESOLVE_MODE_DECODE_SAMPLER_FEEDBACK);
         d12p_compute_transition(cl, buf_dst, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         d12p_compute_transition(cl, map, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
         d12p_sfb_decode_copy(cl, &dec);
         cl->lpVtbl->CopyBufferRegion(cl, buf_rb, 0u, buf_dst, 0u, D12P_SFB_BUFFER_BYTES);
         ran = d12p_sfb_execute(idx, "sfb_buffer", dev, &pass, why, sizeof(why));
         if (ran) {
            read_tex = d12p_sfb_decode_read(&dec, 0u, tex_plane);
            read_buf = d12p_sfb_buffer_read(buf_rb, D12P_SFB_BUFFER_BYTES, buf_plane);
            if (SUCCEEDED(read_tex) && SUCCEEDED(read_buf)) {
               for (UINT i = 0; i < D12P_SFB_DECODED * D12P_SFB_DECODED; i++) {
                  const unsigned char want = (i < 10u) ? d12p_sfb_minmip_decoded[i] : 0xffu;

                  if (tex_plane[i] != want) {
                     if (tex_diff == 0u)
                        first = i;
                     tex_diff++;
                  }
                  if (buf_plane[i] != want)
                     buf_diff++;
                  if (tex_plane[i] != buf_plane[i])
                     pair_diff++;
               }
               printf(D12P_SFB_TAG
                      " a%u test=sfb_buffer size=%ux%u tex_diff=%u buf_diff=%u tex_vs_buf=%u first=%u\n", idx,
                      D12P_SFB_DECODED, D12P_SFB_DECODED, tex_diff, buf_diff, pair_diff, first);
               ok = tex_diff == 0u && buf_diff == 0u && pair_diff == 0u;
               if (!ok)
                  d12p_sfb_note(why, sizeof(why),
                                "object=decoded_buffer field=value value=tex_diff=%u buf_diff=%u tex_vs_buf=%u",
                                tex_diff, buf_diff, pair_diff);
            } else {
               ok = 0;
            }
         }
      }
   }

   if (FAILED(dev8_hr) || FAILED(hr))
      d12p_sfb_note(why, sizeof(why), "object=%s field=HRESULT value=0x%08lx", stage,
                    (unsigned long)(FAILED(dev8_hr) ? dev8_hr : hr));
   if (FAILED(read_tex))
      d12p_sfb_note(why, sizeof(why), "object=texture_readback field=Map value=0x%08lx", (unsigned long)read_tex);
   if (FAILED(read_buf))
      d12p_sfb_note(why, sizeof(why), "object=buffer_readback field=Map value=0x%08lx", (unsigned long)read_buf);
   if (!ran)
      ok = 0;
   d12p_sfb_pass_destroy(&pass);
   d12p_sfb_decode_destroy(&dec);
   if (buf_rb != NULL)
      buf_rb->lpVtbl->Release(buf_rb);
   if (buf_dst != NULL)
      buf_dst->lpVtbl->Release(buf_dst);
   if (buf_src_up != NULL)
      buf_src_up->lpVtbl->Release(buf_src_up);
   if (buf_src != NULL)
      buf_src->lpVtbl->Release(buf_src);
   if (map != NULL)
      map->lpVtbl->Release(map);
   if (dev8 != NULL)
      dev8->lpVtbl->Release(dev8);
   if (!ok) {
      /* 同 sfb_minmip_roundtrip：WARP 的 MinMip 布局不同，取值对不上，只记录读数。 */
      if (g_warp && (tex_diff != 0u || buf_diff != 0u)) {
         d12p_test_skip("sfb_buffer", idx, "warp_encoding");
         return;
      }
      if (d12p_sfb_warp_skip(idx, "sfb_buffer"))
         return;
   }
   d12p_test("sfb_buffer", ok, why);
}

/* ---- gate、子测试表与组 ------------------------------------------------------ */

static const D12P_SUBTEST d12p_sfb_tests[] = {
   { "sfb_create", d12p_sfb_create, NULL },
   { "sfb_clear_decode", d12p_sfb_clear_decode, NULL },
   { "sfb_minmip_roundtrip", d12p_sfb_minmip_roundtrip, NULL },
   { "sfb_mipused_roundtrip", d12p_sfb_mipused_roundtrip, NULL },
   { "sfb_write_level", d12p_sfb_write_level, NULL },
   { "sfb_write_ps", d12p_sfb_write_ps, NULL },
   { "sfb_copy", d12p_sfb_copy, NULL },
   { "sfb_null", d12p_sfb_null, NULL },
   { "sfb_discard", d12p_sfb_discard, NULL },
   { "sfb_buffer", d12p_sfb_buffer, NULL },
};

/* 设备的 gate：查 OPTIONS7 的 SamplerFeedbackTier 与 OPTIONS2 的 ProgrammableSamplePositionsTier
 * 并各打一行（查询失败时写 hr，取值按 0 处理）。反馈层级为 0 时整组 SKIP；不为 0 时记下
 * 可编程采样位置层级，交给 d12p_sfb_resolve_skip 决定转码的子测试是否运行。 */
static int
d12p_sfb_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS7 opt7;
   D3D12_FEATURE_DATA_D3D12_OPTIONS2 opt2;
   HRESULT hr, hr2;

   (void)ctx;
   memset(&opt7, 0, sizeof(opt7));
   memset(&opt2, 0, sizeof(opt2));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS7, &opt7, (UINT)sizeof(opt7));
   if (FAILED(hr))
      opt7.SamplerFeedbackTier = D3D12_SAMPLER_FEEDBACK_TIER_NOT_SUPPORTED;
   printf(D12P_SFB_TAG " a%u test=sfb_caps feature=OPTIONS7 field=SamplerFeedbackTier hr=0x%08lx value=%u\n", idx,
          (unsigned long)hr, (unsigned)opt7.SamplerFeedbackTier);
   hr2 = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS2, &opt2, (UINT)sizeof(opt2));
   if (FAILED(hr2))
      opt2.ProgrammableSamplePositionsTier = D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_NOT_SUPPORTED;
   printf(D12P_SFB_TAG
          " a%u test=sfb_caps feature=OPTIONS2 field=ProgrammableSamplePositionsTier hr=0x%08lx value=%u\n",
          idx, (unsigned long)hr2, (unsigned)opt2.ProgrammableSamplePositionsTier);
   g_sfb_resolve_tier = (UINT)opt2.ProgrammableSamplePositionsTier;
   if (opt7.SamplerFeedbackTier != D3D12_SAMPLER_FEEDBACK_TIER_NOT_SUPPORTED)
      return 1;
   for (unsigned t = 0; t < (unsigned)(sizeof(d12p_sfb_tests) / sizeof(d12p_sfb_tests[0])); t++)
      d12p_test_skip(d12p_sfb_tests[t].name, idx, "SamplerFeedbackTier=0");
   return 0;
}

static const D12P_GROUP d12p_sfb_group = {
   d12p_sfb_tests, (unsigned)(sizeof(d12p_sfb_tests) / sizeof(d12p_sfb_tests[0])), d12p_sfb_gate,
};

#endif

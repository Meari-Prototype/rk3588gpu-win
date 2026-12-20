// 平铺资源层级 2 的逐采样最小 LOD 钳制着色器：在计算着色器下通过 SampleGrad
// 给定 ddx=(ddx_x, 0)、ddy=(0, ddy_y) 使计算 LOD 为 0，并从根常量传入动态钳制值
// min_lod_clamp（取 0、1、2）。t0 是 3 级纹理 SRV，s0 是点采样器，u0 是输出原始 UAV。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float4> tex0 : register(t0, space0);
SamplerState samp0 : register(s0, space0);
RWByteAddressBuffer outbuf : register(u0, space0);

cbuffer params : register(b0, space0)
{
   float min_lod_clamp;
   uint out_off;
   float ddx_x;
   float ddy_y;
};

[numthreads(1, 1, 1)]
void main()
{
   float4 val = tex0.SampleGrad(samp0, float2(0.5f, 0.5f), float2(ddx_x, 0.0f), float2(0.0f, ddy_y),
                                int2(0, 0), min_lod_clamp);
   uint r = (uint)(val.x * 255.0f + 0.5f);
   outbuf.Store(out_off, r);
}

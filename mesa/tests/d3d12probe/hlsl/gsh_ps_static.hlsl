// -gsh 的 gsh_ps_static：像素段经根签名里像素可见的静态采样器 s0 采样 t0 的 4x4 纹理，
// 结果写进 u1 的原始 UAV 缓冲，由程序读回比对。渲染目标是 4x4，视口与之相同，
// 每个像素各执行一次。s0 没有描述符堆里的采样器，只能来自根签名的静态采样器
// （点采样、三个方向都是 CLAMP）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-PGFX
//
// 每个像素 (x, y)（i = y * 4 + x）取三次，各写一个双字：
//   第 i 个       纹素中心 ((x + 0.5) / 4, (y + 0.5) / 4)，得纹素 i。
//   第 16 + i 个  纹素内偏右下 ((x + 0.8) / 4, (y + 0.8) / 4)。点采样得纹素 i；线性过滤
//                 会混入右侧与下方的纹素，除右下角的像素外值都不同。
//   第 32 + i 个  纹素中心再加 1.0，坐标落在 (1, 2) 之间。CLAMP 得纹素 15（右下角）；
//                 WRAP 得纹素 i，MIRROR 得纹素 15 - i，BORDER 得边框色 0。
// 纹素中心一处只说明采样器能用；后两处在采样器状态不是根签名给的状态时不符，
// 用来确认像素段用的就是这份静态采样器。
Texture2D<float4> tex0 : register(t0, space0);
SamplerState samp : register(s0, space0);
RWByteAddressBuffer outbuf : register(u1, space0);

// 与 cs_tex_static 的 Pack 相同：UNORM8 的四个通道还原为字节，R 在最低位
uint Pack(float4 v)
{
   uint r = (uint)(v.x * 255.0f + 0.5f);
   uint g = (uint)(v.y * 255.0f + 0.5f);
   uint b = (uint)(v.z * 255.0f + 0.5f);
   uint a = (uint)(v.w * 255.0f + 0.5f);
   return r | (g << 8) | (b << 16) | (a << 24);
}

float4 main(float4 pos : SV_Position) : SV_Target
{
   uint2 p = (uint2)pos.xy;
   uint i = p.y * 4u + p.x;
   float2 base = (float2)p;
   float4 center = tex0.SampleLevel(samp, (base + 0.5f) * 0.25f, 0.0f);
   float4 inner = tex0.SampleLevel(samp, (base + 0.8f) * 0.25f, 0.0f);
   float4 outside = tex0.SampleLevel(samp, (base + 0.5f) * 0.25f + 1.0f, 0.0f);

   outbuf.Store(i * 4u, Pack(center));
   outbuf.Store((16u + i) * 4u, Pack(inner));
   outbuf.Store((32u + i) * 4u, Pack(outside));
   return center;
}

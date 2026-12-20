// -sm6 的 sm67_int_sample：SampleLevel 对 R32_UINT 纹理取一个整数纹素，uv 与输出
// 下标取自根常量 b0。采样器点过滤、寻址 BORDER、整数边框色，uv 出界时取边框色
// 0xdead。纹理 4x4，纹素是 0x100 + y * 4 + x。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<uint> t : register(t0, space0);
SamplerState s : register(s0, space0);
RWByteAddressBuffer u : register(u0, space0);
cbuffer c : register(b0, space0)
{
   float2 uv;
   uint base;
};

[numthreads(1, 1, 1)]
void main()
{
   u.Store(base * 4u, t.SampleLevel(s, uv, 0.0f));
}

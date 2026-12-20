// 计算着色器：按 (x, y) 取 t0 的纹素，把 x * 100 + y 写进 u0 的第 y * 64 + x 个元素。
// 纹理是 64×64 的 R32G32_UINT，像素着色器把像素坐标（列、行）写进它的两个通道。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<uint2> in_tex : register(t0);
RWBuffer<uint> out_buf : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   uint2 p = id.xy;
   uint2 v = in_tex.Load(int3((int)p.x, (int)p.y, 0));

   out_buf[p.y * 64u + p.x] = v.x * 100u + v.y;
}

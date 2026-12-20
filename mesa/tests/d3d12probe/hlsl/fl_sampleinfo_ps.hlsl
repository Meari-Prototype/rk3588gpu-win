// 像素着色器：不绑渲染目标，把光栅化采样数与 1 号采样的位置写到 R32_UINT 可读写纹理。
// 按列号除以 3 的余数分三类：余 0 的列写 GetRenderTargetSampleCount()，余 1 与余 2 的列
// 写 GetRenderTargetSamplePosition(1) 的 x 与 y 分量的位模式（asuint）。无附件、强制采样
// 数为 c 的管线上读回这两个查询的回答，与 WARP 逐像素比较（WARP 按 SampleDesc.Count 回答）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWTexture2D<uint> outtex : register(u0);

void main(float4 pos : SV_Position)
{
   const uint2 p = uint2(pos.xy);
   const float2 sp = GetRenderTargetSamplePosition(1);
   const uint col = p.x % 3u;
   uint v = GetRenderTargetSampleCount();

   if (col == 1u)
      v = asuint(sp.x);
   else if (col == 2u)
      v = asuint(sp.y);
   outtex[p] = v;
}

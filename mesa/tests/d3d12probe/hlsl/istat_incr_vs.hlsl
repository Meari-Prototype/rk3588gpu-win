// 顶点着色器：位移 = 根常量的前两个分量 + 由第三个根常量选出的位移。第三个根常量由
// 递增常量设置，值是这条命令在本次执行里的序号（第一条 0，逐条加 1）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer Args : register(b0, space0)
{
   float2 disp;
   uint index;
};

struct VSOutput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

VSOutput main(float3 pos : POSITION)
{
   static const float2 table[4] = {
      float2(0.0f, 0.0f), float2(-0.45f, 0.0f), float2(0.45f, 0.0f), float2(0.0f, 0.45f)
   };
   VSOutput output;

   output.pos = float4(pos.xy + disp + table[min(index, 3u)], pos.z, 1.0f);
   output.uv = float2(1.0f, 0.0f);
   return output;
}

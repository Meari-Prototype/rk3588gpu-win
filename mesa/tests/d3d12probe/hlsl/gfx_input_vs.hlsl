// 顶点着色器：两个输入，与 gfx_input 的两元素输入布局对应。
// POSITION 在输入槽 0（R32G32B32_FLOAT），TEXCOORD 在输入槽 1（R32G32_FLOAT）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float3 pos : POSITION;
   float2 uv : TEXCOORD;
};

struct VSOutput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

VSOutput main(VSInput input)
{
   VSOutput output;
   output.pos = float4(input.pos, 1.0f);
   output.uv = input.uv;
   return output;
}

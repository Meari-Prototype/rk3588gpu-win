// 顶点着色器：POSITION 逐顶点，OFFSET 逐实例。draw_inst 用它把同一个四边形
// 按实例偏移摆到左右两处。
// 输出的 TEXCOORD 是常量（1, 0）：像素着色器 gfx_interp_ps 读它，得到固定的颜色，
// 因此两个实例的颜色相同，判定只看位置。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float3 pos : POSITION;
   float2 offset : OFFSET;
};

struct VSOutput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

VSOutput main(VSInput input)
{
   VSOutput output;
   output.pos = float4(input.pos.xy + input.offset, input.pos.z, 1.0f);
   output.uv = float2(1.0f, 0.0f);
   return output;
}

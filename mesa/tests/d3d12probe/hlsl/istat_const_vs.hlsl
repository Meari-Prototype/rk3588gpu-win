// 顶点着色器：位移取自根签名的两个 32 位根常量（x、y）。命令签名把这两个常量放在
// 每条命令的参数缓冲里，因此同一份几何可以按命令摆到不同的位置。
// 输出的 TEXCOORD 是常量（1, 0），像素着色器 gfx_interp_ps 据此写固定的颜色。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer Disp : register(b0, space0)
{
   float2 disp;
};

struct VSOutput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

VSOutput main(float3 pos : POSITION)
{
   VSOutput output;
   output.pos = float4(pos.xy + disp, pos.z, 1.0f);
   output.uv = float2(1.0f, 0.0f);
   return output;
}

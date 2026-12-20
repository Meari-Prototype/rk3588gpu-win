// 顶点着色器：位移取自根常量缓冲视图指向的常量缓冲（b0）的第一个元素。命令签名把
// 每条命令的常量缓冲地址放在参数缓冲里，因此同一份几何可以按命令摆到不同的位置。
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

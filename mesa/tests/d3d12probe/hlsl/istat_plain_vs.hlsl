// 顶点着色器：POSITION 逐顶点，原样摆到裁剪空间。给只改索引缓冲的命令签名用。
// 输出的 TEXCOORD 是常量（1, 0），像素着色器 gfx_interp_ps 据此写固定的颜色。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSOutput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

VSOutput main(float3 pos : POSITION)
{
   VSOutput output;
   output.pos = float4(pos, 1.0f);
   output.uv = float2(1.0f, 0.0f);
   return output;
}

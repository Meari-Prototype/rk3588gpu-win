// 像素着色器：颜色取自根着色器资源视图指向的缓冲的第 0 项。命令签名把每条命令的
// 资源地址放在参数缓冲里，因此四条命令各用一种颜色。
// 用结构化缓冲而不是 Buffer<float4>：根 SRV 描述符只给出地址，类型缓冲的元素格式
// 要由着色器给出，结构化缓冲的步长写在着色器里。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
StructuredBuffer<float4> color : register(t0, space0);

float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
   return float4(color[0].rgb, 1.0f);
}

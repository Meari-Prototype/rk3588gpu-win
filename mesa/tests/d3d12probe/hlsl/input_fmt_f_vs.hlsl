// 顶点着色器（-input 的 input_formats，浮点、UNORM 与 SNORM 类格式共用）：输入只有一个
// 元素 V（输入槽 0、按顶点），取数格式就是被测的 DXGI 格式，数值类型与 float4 相符。
// 根常量 b0 是被测格式在允许格式表里的序号（0～46）：模式 A、B 两个顶点分别画进 16×8
// 渲染目标的第 (序号 % 8) × 2 + SV_VertexID 列与第 序号 / 8 行，像素中心在 NDC 的
// ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 4)（渲染目标宽 16、高 8，半宽 8、半高 4）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer FmtConsts : register(b0, space0)
{
   uint fmt_index;
};

struct VSInput
{
   float4 v : V;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation float4 v : VF;
};

VSOutput main(VSInput input, uint vid : SV_VertexID)
{
   VSOutput output;
   uint x = (fmt_index % 8u) * 2u + vid;
   uint y = fmt_index / 8u;
   output.pos = float4(((float)x + 0.5f) / 8.0f - 1.0f, 1.0f - ((float)y + 0.5f) / 4.0f, 0.0f, 1.0f);
   output.v = input.v;
   return output;
}

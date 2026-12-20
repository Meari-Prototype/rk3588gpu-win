// 顶点着色器（-input 的 input_unbound）：布局两个元素——POS 在输入槽 0（R32G32B32_FLOAT）、
// B 在输入槽 2（R32G32B32_FLOAT）。B 以 float4 声明：槽 2 绑上时第四分量取缺省 1.0，
// 未绑定（IASetVertexBuffers 传 BufferLocation 为 0 的视图）时四个分量都是 0，不取缺省
// 值（D3D11.3 功能规范 8.20）。根常量 b0 是绘制序号：三次绘制各画一个点，分别落在
// 第 0～2 列、第 0 行。POS 取一次加进位置的 z，使它留在输入签名里。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer UnbndConsts : register(b0, space0)
{
   uint draw_index;
};

struct VSInput
{
   float3 pos : POS;
   float4 b : B;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 ids : IDS;
};

VSOutput main(VSInput input)
{
   VSOutput output;
   output.pos = float4(((float)draw_index + 0.5f) / 8.0f - 1.0f, 1.0f - 0.5f / 8.0f, abs(input.pos.x) * 0.000001f, 1.0f);
   output.ids = asuint(input.b);
   return output;
}

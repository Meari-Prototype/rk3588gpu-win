// 顶点着色器（-input 的 input_offsets）：五个元素 A～E 都在输入槽 0、按顶点——A
// R8_UNORM 追加偏移 0、B R32_FLOAT 追加 4、C R16G16_UINT 显式 8、D R8_UINT 显式 2、
// E R32_UINT 追加 4（前一元素是 D：终点 3 按 min(4, 4) 对齐回 4，与 B 同一字节）。根
// 常量 b0 是行号：第一次绘制（步长 16 的视图）画第 0 行，第二次绘制（步长 0 的视图）
// 画第 1 行；四个顶点都按 SV_VertexID 画在第 0～3 列、像素中心在 NDC 的
// ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8)。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer OffConsts : register(b0, space0)
{
   uint row;
};

struct VSInput
{
   float a : A;
   float b : B;
   uint2 c : C;
   uint d : D;
   uint e : E;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 lo : OFFLO;
   nointerpolation uint2 hi : OFFHI;
};

VSOutput main(VSInput input, uint vid : SV_VertexID)
{
   VSOutput output;
   output.pos = float4(((float)vid + 0.5f) / 8.0f - 1.0f, 1.0f - ((float)row + 0.5f) / 8.0f, 0.0f, 1.0f);
   output.lo = uint4(asuint(input.a), asuint(input.b), input.c.x, input.c.y);
   output.hi = uint2(input.d, input.e);
   return output;
}

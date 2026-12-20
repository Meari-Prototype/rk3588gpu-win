// 顶点着色器（-input 的 input_unused）：布局三个元素——POS（槽 0、R32G32_FLOAT、追加
// 偏移 0）、EXTRA（槽 0、R32G32B32A32_FLOAT、追加偏移 8）与 COLOR（槽 0、R32_UINT、
// 追加偏移 24）。EXTRA 不在本着色器的输入里：未被读取的元素只参与偏移计算、不产生
// 属性，管线状态须建成。COLOR 必须从偏移 24 读出——若读到了 EXTRA 在偏移 8 的字节，
// 判据即失败。POS 取一次加进位置的 z（乘 1e-6），使编译器把它保留在输入签名里。四个
// 顶点按 SV_VertexID 画在第 0～3 列、第 0 行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float2 pos : POS;
   uint color : COLOR;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 ids : IDS;
};

VSOutput main(VSInput input, uint vid : SV_VertexID)
{
   VSOutput output;
   output.pos = float4(((float)vid + 0.5f) / 8.0f - 1.0f, 1.0f - 0.5f / 8.0f, abs(input.pos.x) * 0.000001f, 1.0f);
   output.ids = uint4(input.color, vid, 1, 0);
   return output;
}

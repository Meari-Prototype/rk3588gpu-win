// 顶点着色器（-input 的 input_oob）：唯一的元素 OOB 在输入槽 1（R32G32B32_FLOAT、
// 按顶点），视图的 SizeInBytes 只够 2 个顶点：Draw(4, 1, 0, 0) 时顶点 0、1 在界内，
// 顶点 2、3 越界——越界取数非缺分量回 0、缺分量（第四分量）回缺省 1.0（D3D11.3 功能
// 规范 8.19.2）。第四分量以 float4 声明读出。四个顶点按 SV_VertexID 画在第 0～3 列、
// 第 0 行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float4 o : OOB;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 ids : IDS;
};

VSOutput main(VSInput input, uint vid : SV_VertexID)
{
   VSOutput output;
   output.pos = float4(((float)vid + 0.5f) / 8.0f - 1.0f, 1.0f - 0.5f / 8.0f, 0.0f, 1.0f);
   output.ids = asuint(input.o);
   return output;
}

// 顶点着色器（-input 的 input_missing）：布局只有 POS（槽 0、R32G32B32_FLOAT、偏移 0），
// 着色器另声明两个没有布局元素的输入 MISSF（float4）与 MISSU（uint4）。运行时对缺失
// 输入的管线状态要么建成（两个输入读出全 0），要么拒绝建管线状态，判法按 WARP 实测
// 的行为定（见 README 与 d3d12probe_input.h）。POS 取一次加进位置的 z，使它留在输入
// 签名里。两个顶点按 SV_VertexID 画在第 0～1 列、第 0 行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float3 pos : POS;
   float4 missf : MISSF;
   uint4 missu : MISSU;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 mf : MF;
   nointerpolation uint4 mu : MU;
};

VSOutput main(VSInput input, uint vid : SV_VertexID)
{
   VSOutput output;
   output.pos = float4(((float)vid + 0.5f) / 8.0f - 1.0f, 1.0f - 0.5f / 8.0f, abs(input.pos.x) * 0.000001f, 1.0f);
   output.mf = asuint(input.missf);
   output.mu = input.missu;
   return output;
}

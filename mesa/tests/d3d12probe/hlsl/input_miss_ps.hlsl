// 像素着色器（-input 的 input_missing）：把顶点段以 nointerpolation 传来的两组 uint4
// 原样写进两个 R32G32B32A32_UINT 渲染目标（建成时两组都须全 0）。同时声明 SV_Position，
// 与顶点段输出的寄存器对位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut
{
   uint4 mf : SV_Target0;
   uint4 mu : SV_Target1;
};

PSOut main(float4 pos : SV_Position, nointerpolation uint4 mf : MF, nointerpolation uint4 mu : MU)
{
   PSOut output;
   output.mf = mf;
   output.mu = mu;
   return output;
}

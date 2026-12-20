// 像素着色器（-input 的 input_offsets）：把顶点段以 nointerpolation 传来的两组值原样
// 写进两个渲染目标——uint4 进 R32G32B32A32_UINT 的 SV_Target0，uint2 进 R32G32_UINT
// 的 SV_Target1。同时声明 SV_Position，与顶点段输出的寄存器对位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut
{
   uint4 lo : SV_Target0;
   uint2 hi : SV_Target1;
};

PSOut main(float4 pos : SV_Position, nointerpolation uint4 lo : OFFLO, nointerpolation uint2 hi : OFFHI)
{
   PSOut output;
   output.lo = lo;
   output.hi = hi;
   return output;
}

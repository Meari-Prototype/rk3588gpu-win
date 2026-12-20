// 像素着色器（-input 的 input_formats，无符号整数类格式）：把顶点段以 nointerpolation
// 传来的 uint4 原样写进 R32G32B32A32_UINT 渲染目标，读回与期望位模式逐位比对。同时
// 声明 SV_Position：运行时的阶段链接按输入寄存器与顶点输出的寄存器对位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
uint4 main(float4 pos : SV_Position, nointerpolation uint4 v : VF) : SV_Target
{
   return v;
}

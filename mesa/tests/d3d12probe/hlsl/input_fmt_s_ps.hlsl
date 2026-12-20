// 像素着色器（-input 的 input_formats，有符号整数类格式）：把顶点段以 nointerpolation
// 传来的 int4 原样写进 R32G32B32A32_SINT 渲染目标，读回与期望位模式逐位比对。同时
// 声明 SV_Position：运行时的阶段链接按输入寄存器与顶点输出的寄存器对位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
int4 main(float4 pos : SV_Position, nointerpolation int4 v : VF) : SV_Target
{
   return v;
}

// 像素着色器（-input 的 input_formats，浮点类格式）：把顶点段以 nointerpolation 传来的
// float4 原样写进 R32G32B32A32_FLOAT 渲染目标。读回的位模式与期望值比对，偏差至多
// 1 个 ULP（WARP 上须精确）。同时声明 SV_Position：运行时的阶段链接按输入寄存器与
// 顶点输出的寄存器对位（与 input_ids_ps 同一写法）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, nointerpolation float4 v : VF) : SV_Target
{
   return v;
}

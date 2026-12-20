// 像素着色器：把两个系统值原样写进 R32G32_UINT 渲染目标，.x 是 VertexID，.y 是
// InstanceID。常量插值取首个顶点（D3D11.3 功能规范 8.14 与 16.4），因此一个三角形内
// 每个像素读到的是该三角形首个顶点的两个值。
// 同时声明 SV_Position：运行时的阶段链接按输入寄存器与顶点输出的寄存器对位，
// 两边声明同样的系统值才能对上。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
uint2 main(float4 pos : SV_Position, nointerpolation uint2 ids : IDS) : SV_Target
{
   return ids;
}

// 像素着色器：把两个系统值原样写进渲染目标。常量插值取首个顶点（D3D11.3 功能规范
// 8.14 与 16.4），因此同一三角形内每个像素读到的是该三角形首个顶点的值。
// 同时声明 SV_Position：运行时的阶段链接按输入寄存器对位，两边声明同样的系统值才能
// 对上。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, nointerpolation float2 ids : IDS) : SV_Target
{
   return float4(ids.x, ids.y, 1.0f, 1.0f);
}

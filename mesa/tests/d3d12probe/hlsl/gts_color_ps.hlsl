// 像素着色器：输出几何着色器传来的顶点色。一个四边形内四个顶点的颜色相同，
// 插值之后仍是这个颜色。
// 同时声明 SV_Position：运行时的阶段链接按输入寄存器与几何着色器输出的寄存器对位，
// 两边声明同样的系统值才能对上。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, float4 color : COLOR0) : SV_Target
{
   return color;
}

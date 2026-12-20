// 像素着色器：输出网格段写的顶点颜色 COLOR0（同一图元的顶点颜色相同，插值后不变）。
// 按 ps_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
float4 main(float4 pos : SV_Position, float4 color : COLOR0) : SV_Target
{
   return color;
}

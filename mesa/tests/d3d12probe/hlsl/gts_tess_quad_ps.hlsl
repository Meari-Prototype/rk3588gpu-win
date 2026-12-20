// 像素着色器（ps_6_0）：原样输出上一阶段（域段或几何段）传来的颜色。
// SV_Position 与上一阶段对位，COLOR0 在两段都是寄存器 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, float4 col : COLOR0) : SV_Target
{
   return col;
}

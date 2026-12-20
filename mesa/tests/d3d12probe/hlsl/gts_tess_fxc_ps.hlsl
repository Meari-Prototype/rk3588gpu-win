// 像素着色器（ps_5_0，fxc 编）：gts_tess_fxc 的像素段，与 gts_tess_quad_ps 同形
// （原样输出上一阶段传来的颜色，SV_Position 与上一阶段对位，COLOR0 在两段都是
// 寄存器 0）。这一项的四个阶段都用 fxc 编成 SM 5.0 的 DXBC 容器，原因见
// gts_tess_fxc_vs.hlsl 的注释。gen-pso-dxil.ps1 -Set gts 生成时用 -Fxc 给出 fxc.exe。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, float4 col : COLOR0) : SV_Target
{
   return col;
}

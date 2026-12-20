// 像素着色器（ps_6_0）：按视口号取颜色，视口 0 红、视口 1 绿。视口号由域段输出，
// SV_Position 与 SV_ViewportArrayIndex 在域段输出与像素段输入的签名里
// 落在同一寄存器（0 与 1）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PS_IN
{
   float4 pos : SV_Position;
   uint vp : SV_ViewportArrayIndex;
};

float4 main(PS_IN i) : SV_Target
{
   return i.vp == 0u ? float4(1.0f, 0.0f, 0.0f, 1.0f) : float4(0.0f, 1.0f, 0.0f, 1.0f);
}

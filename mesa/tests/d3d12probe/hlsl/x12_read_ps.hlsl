// 像素着色器：读渲染目标自身（t0）的同一像素，输出它的颜色、alpha 取 0.5，
// 由管线状态的混合与目标混合。只有 rpass_discard 用它：读正在写的渲染目标是 D3D12
// 不允许的用法，读到的内容不判，这一项的结果不作为驱动合规与否的依据。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
Texture2D<float4> x12_target : register(t0);

float4 main(float4 pos : SV_Position) : SV_Target
{
   float4 c = x12_target.Load(int3((int2)pos.xy, 0));

   return float4(c.rgb, 0.5f);
}

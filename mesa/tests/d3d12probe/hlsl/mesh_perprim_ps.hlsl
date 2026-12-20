// 像素着色器：读网格段写的每图元颜色与 SV_PrimitiveID。图元 0 应为 (200,40,40)、
// 图元 1 应为 (40,40,200)；读到的颜色与图元号不对应时输出红色 (255,0,0)，读回比对
// 据此判出每图元输入接错。按 ps_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
float4 main(float4 pos : SV_Position, nointerpolation float4 color : COLOR1,
            uint id : SV_PrimitiveID) : SV_Target
{
   const float4 want = (id == 0u) ? float4(200.0f, 40.0f, 40.0f, 255.0f) / 255.0f
                                  : float4(40.0f, 40.0f, 200.0f, 255.0f) / 255.0f;

   if (id > 1u || any(abs(color - want) > 0.5f / 255.0f))
      return float4(1.0f, 0.0f, 0.0f, 1.0f);
   return color;
}

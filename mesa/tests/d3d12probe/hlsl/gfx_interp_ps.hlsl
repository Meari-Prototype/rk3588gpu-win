// 像素着色器：读插值后的 TEXCOORD。
// 同时声明 SV_Position：运行时的阶段链接按输入寄存器与顶点输出的寄存器对位
// （顶点的用户在寄存器 1，像素的用户在寄存器 0），两边声明同样的系统值才能对上。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
   return float4(uv, pos.z, 1.0f);
}

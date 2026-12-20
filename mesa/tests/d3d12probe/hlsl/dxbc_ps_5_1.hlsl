// -gsh 的 DXBC 子测试用的像素段（ps_5_1）：读顶点段给出的插值量并输出颜色。
// 输入同时声明 SV_Position，运行时的阶段链接按签名对位；不采样、不写 UAV。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSIn {
   float4 pos : SV_Position;
   float2 uv : TEXCOORD0;
};

float4 main(PSIn i) : SV_Target
{
   return float4(i.uv, 0.5f, 1.0f);
}

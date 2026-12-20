// -gsh 的 DXBC 子测试用的顶点段（vs_5_1）：输出 SV_Position 与一个插值量。
// 与同档的像素段组成"带插值量的两段"管线：像素读 TEXCOORD0，阶段链接按
// 签名对位。位置与插值量都取常量；只建管线状态，不绘制。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSOut {
   float4 pos : SV_Position;
   float2 uv : TEXCOORD0;
};

VSOut main()
{
   VSOut o;
   o.pos = float4(0.0f, 0.0f, 0.0f, 1.0f);
   o.uv = float2(0.5f, 0.5f);
   return o;
}

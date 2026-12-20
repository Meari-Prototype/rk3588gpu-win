// -gsh 的 DXBC 子测试用的像素段（ps_5_0）：没有输入，输出常量颜色。
// 与同档的顶点段组成"两段都是 DXBC"的一份管线；不读插值量，避免阶段链接对
// 输入寄存器的额外约束。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Target
{
   return float4(0.25f, 0.5f, 0.75f, 1.0f);
}

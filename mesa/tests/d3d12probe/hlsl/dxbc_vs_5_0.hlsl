// -gsh 的 DXBC 子测试用的顶点段（vs_5_0）：没有输入，只输出 SV_Position。
// 给"两段都是 DXBC"与"DXBC 顶点加 DXIL 像素"两份管线用。位置取常量；只建
// 管线状态，不建输入布局、不绘制。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Position
{
   return float4(0.0f, 0.0f, 0.0f, 1.0f);
}

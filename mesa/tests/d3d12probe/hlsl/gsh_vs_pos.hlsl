// -gsh 的管线子测试 gsh_pssv 与 gsh_uav 用的顶点段：没有输入，只输出 SV_Position。
// 与 gfx_internal_vs 同形；像素段只声明 SV_Position 一类的系统值，两段不传插值量。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Position
{
   return float4(0.0f, 0.0f, 0.0f, 1.0f);
}

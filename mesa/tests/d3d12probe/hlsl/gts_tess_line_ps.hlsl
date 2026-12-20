// 像素着色器（ps_6_0）：输出红色。gts_tess_lines 的四条等值线用这一份。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Target
{
   return float4(1.0f, 0.0f, 0.0f, 1.0f);
}

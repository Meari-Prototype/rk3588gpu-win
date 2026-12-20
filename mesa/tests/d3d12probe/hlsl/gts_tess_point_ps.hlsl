// 像素着色器（ps_6_0）：输出绿色。gts_tess_points 的 9 个点与 gts_tess_winding
// 画出的顺时针一半用这一份。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Target
{
   return float4(0.0f, 1.0f, 0.0f, 1.0f);
}

// 顶点着色器（vs_5_0，fxc 编）：gts_tess_fxc 的控制点，与 gts_tess_corner_vs 同形
// （按 SV_VertexID 输出 NDC 四角的四个控制点）。这一项的四个阶段都用 fxc 编成 SM 5.0
// 的 DXBC 容器：运行时拒绝 DXBC 与 DXIL 在同一份管线状态里混用（ CreateGraphicsPipeline
// State 以 E_INVALIDARG 拒绝，WARP 实测），只有外壳与域两段用 fxc 时管线状态建不成。
// gen-pso-dxil.ps1 -Set gts 生成时用 -Fxc 给出 fxc.exe。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
static const float2 corners[4] = {
   { -1.0f, 1.0f },
   { 1.0f, 1.0f },
   { -1.0f, -1.0f },
   { 1.0f, -1.0f },
};

float4 main(uint id : SV_VertexID) : POSITION
{
   const float2 c = corners[id % 4u];

   return float4(c.x, c.y, 0.0f, 1.0f);
}

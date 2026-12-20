// -gsh 的 gsh_pssv 第八项：双源混合的形状，SV_Target0 与 SV_Target1 各一份颜色。
// 混合状态的目标 0 用双源因子（SRC1_COLOR/INV_SRC1_COLOR）时管线组装置变体键的
// dual_source_blending；本项只核对带双源混合的一份管线状态能建。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut {
   float4 color0 : SV_Target0;
   float4 color1 : SV_Target1;
};

PSOut main(float4 pos : SV_Position)
{
   PSOut o;
   o.color0 = float4(0.25, 0.5, 0.75, 1.0);
   o.color1 = pos;
   return o;
}

// 域着色器（ds_6_0）：gts_tess_points 的四边形域。整数划分 2 的域点只有
// (u,v) ∈ {0, 0.5, 1}²，把每个域点放到像素中心 (8+24u+0.5, 8+24v+0.5)，点图元
// 各盖住所在的那一个像素。控制点的位置不进入这一项的判据，只按补丁原样传过。
// 运行时要求域段的补丁常量输入签名与外壳段的补丁常量输出签名逐项一致，因此这里
// 用同一个 HS_COUT 结构作为第一个参数（内容不读）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct DS_IN
{
   float4 pos : POSITION;
};
struct HS_COUT
{
   float edge[4] : SV_TessFactor;
   float inside[2] : SV_InsideTessFactor;
};
struct DS_OUT
{
   float4 pos : SV_Position;
};

[domain("quad")]
DS_OUT main(HS_COUT pc, float2 dloc : SV_DomainLocation, OutputPatch<DS_IN, 4> op)
{
   DS_OUT o;

   o.pos = float4((24.0f * dloc.x - 23.5f) / 32.0f, (23.5f - 24.0f * dloc.y) / 32.0f, 0.0f, 1.0f);
   return o;
}

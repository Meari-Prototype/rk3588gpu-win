// 域着色器（ds_6_0）：gts_tess_quad 与 gts_tess_primid 的四边形域。位置对四个控制点
// 双线性插值（控制点在四边形的左上、右上、左下、右下），颜色取 (u, v, 0.5, 1)：
// 控制点在 NDC 四角时，像素中心的 (u,v) 恰为 ((x+0.5)/64, (y+0.5)/64)。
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
   float4 col : COLOR0;
};

[domain("quad")]
DS_OUT main(HS_COUT pc, float2 dloc : SV_DomainLocation, OutputPatch<DS_IN, 4> op)
{
   DS_OUT o;
   float4 top = lerp(op[0].pos, op[1].pos, dloc.x);
   float4 bot = lerp(op[2].pos, op[3].pos, dloc.x);

   o.pos = lerp(top, bot, dloc.y);
   o.col = float4(dloc.x, dloc.y, 0.5f, 1.0f);
   return o;
}

// 域着色器（ds_5_0，fxc 编）：gts_tess_fxc 的四边形域，与 gts_tess_quad_ds 同形
// （位置对四个控制点双线性插值，颜色 (u, v, 0.5, 1)），但用 SM 5.0 的域编出。本文件是
// gen-pso-dxil.ps1 -Set gts 里仅有的两份 fxc 档之一（另一份是 hs_5_0 的外壳），生成时
// 用 -Fxc 给出 fxc.exe。运行时要求域段的补丁常量输入签名与外壳段的补丁常量输出签名
// 逐项一致，因此这里用同一个 HS_COUT 结构作为第一个参数（内容不读）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct HS_COUT
{
   float edge[4] : SV_TessFactor;
   float inside[2] : SV_InsideTessFactor;
};
struct DS_IN
{
   float4 pos : POSITION;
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

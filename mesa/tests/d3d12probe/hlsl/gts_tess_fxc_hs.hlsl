// 外壳着色器（hs_5_0，fxc 编）：gts_tess_fxc 的四边形域补丁，与 gts_tess_quad4_hs
// 同形（整数划分、因子全 4、顺时针三角形、4 个输出控制点原样传给域段），但用 SM 5.0
// 的外壳编出：控制点阶段（分叉）与补丁常量阶段（合并）都在这一份里。本文件是
// gen-pso-dxil.ps1 -Set gts 里仅有的两份 fxc 档之一（另一份是 ds_5_0 的域），生成时
// 用 -Fxc 给出 fxc.exe。开发板上由驱动日志取回运行时交给驱动的程序版本（探针明细行
// 同时从容器的程序块读出主次版本）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct HS_IN
{
   float4 pos : POSITION;
};
struct HS_OUT
{
   float4 pos : POSITION;
};
struct HS_COUT
{
   float edge[4] : SV_TessFactor;
   float inside[2] : SV_InsideTessFactor;
};

HS_COUT hsconst()
{
   HS_COUT o;

   o.edge[0] = 4.0f;
   o.edge[1] = 4.0f;
   o.edge[2] = 4.0f;
   o.edge[3] = 4.0f;
   o.inside[0] = 4.0f;
   o.inside[1] = 4.0f;
   return o;
}

[domain("quad")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 4> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}

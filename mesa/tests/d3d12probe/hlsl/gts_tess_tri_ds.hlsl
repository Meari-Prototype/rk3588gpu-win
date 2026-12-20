// 域着色器（ds_6_0）：gts_tess_winding 与 gts_tess_gs 的三角域。位置按域点
// (u,v,w) 对三个控制点加权求和（因子 1 时三个域点恰是三个控制点）。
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
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
};
struct DS_OUT
{
   float4 pos : SV_Position;
};

[domain("tri")]
DS_OUT main(HS_COUT pc, float3 dloc : SV_DomainLocation, OutputPatch<DS_IN, 3> op)
{
   DS_OUT o;

   o.pos = dloc.x * op[0].pos + dloc.y * op[1].pos + dloc.z * op[2].pos;
   return o;
}

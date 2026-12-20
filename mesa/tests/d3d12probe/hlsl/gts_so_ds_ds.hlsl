// 域着色器（ds_6_0）：gts_so_ds 的三角域。位置取 u·A + v·B + w·C（A、B、C 是三个
// 控制点），TEXCOORD0 取域点的 (u, v, w, 1)。三角域、整数划分、因子全 1 时只生成
// 一个三角形，三个域点恰为 (1,0,0)、(0,1,0)、(0,0,1)，探针按这个集合判流输出缓冲。
// 运行时要求域段的补丁常量输入签名与外壳段的补丁常量输出签名逐项一致，因此这里
// 用与外壳同一形状的 HS_COUT 结构作为第一个参数（内容不读）。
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
   float4 data : TEXCOORD0;
};

[domain("tri")]
DS_OUT main(HS_COUT pc, float3 dloc : SV_DomainLocation, OutputPatch<DS_IN, 3> op)
{
   DS_OUT o;

   o.pos = dloc.x * op[0].pos + dloc.y * op[1].pos + dloc.z * op[2].pos;
   o.data = float4(dloc.x, dloc.y, dloc.z, 1.0f);
   return o;
}

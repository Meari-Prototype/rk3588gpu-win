// 域着色器（ds_6_0）：gts_tess_cull 的三角域。按 SV_PrimitiveID（补丁拓扑时从外壳段起
// 是补丁号）对 register(u0, space0) 的 RWByteAddressBuffer 的第 pid 个双字原子加一：
// 被剔除的补丁不执行域段，计数保持 0；画出的补丁计数大于 0（期望值按规范 11.7.11 的
// 剔除规则：边因子 <= 0 或 NaN 的补丁不执行域段）。主机在绘制前清零这五个双字、绘制后拷回读回。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer uav : register(u0, space0);

struct HS_COUT
{
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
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

[domain("tri")]
DS_OUT main(HS_COUT pc, float3 dloc : SV_DomainLocation, OutputPatch<DS_IN, 3> op, uint pid : SV_PrimitiveID)
{
   DS_OUT o;

   o.pos = dloc.x * op[0].pos + dloc.y * op[1].pos + dloc.z * op[2].pos;
   o.col = float4(1.0f, 0.0f, 0.0f, 1.0f);
   uav.InterlockedAdd(4u * pid, 1u);
   return o;
}

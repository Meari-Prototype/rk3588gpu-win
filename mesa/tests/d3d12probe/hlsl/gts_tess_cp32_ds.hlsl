// 域着色器（ds_6_0）：gts_tess_cp 的 N=32 补丁。把补丁常量的和（CPSUM，外壳段算出的
// 输入控制点之和）按 SV_PrimitiveID（补丁号）写进 register(u0, space0) 的
// RWByteAddressBuffer 的第 pid 个双字；主机在绘制前清零、绘制后拷回读回，期望值
// 期望值按上面的补丁常量规则算出。像素不判，位置取首个控制点（不进入判据）。运行时要求域段的
// 补丁常量输入签名与外壳段的补丁常量输出签名逐项一致，因此这里用同一个 HS_COUT 结构
// 作为第一个参数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer uav : register(u0, space0);

struct HS_COUT
{
   float edge[4] : SV_TessFactor;
   float inside[2] : SV_InsideTessFactor;
   float sum : CPSUM;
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
DS_OUT main(HS_COUT pc, float2 dloc : SV_DomainLocation, OutputPatch<DS_IN, 32> op, uint pid : SV_PrimitiveID)
{
   DS_OUT o;

   o.pos = op[0].pos;
   o.col = float4(0.0f, 1.0f, 0.0f, 1.0f);
   uav.Store(4u * pid, asuint(pc.sum));
   return o;
}

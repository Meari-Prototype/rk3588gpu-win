// 域着色器（ds_6_0）：gts_tess_spacing 的等值线域。每个域点把 SV_DomainLocation 的
// (u,v) 原样写进 register(u0, space0) 的 RWByteAddressBuffer：原子计数器（字节 0）取
// 下标，条目自字节 16 起、每条 8 字节（u 在前、v 在后）。主机按下面的规则
// 判：各划分的段数与不同 u 的个数、整数与 2 的幂的 u 逐位等于 i/段数的 16 位定点浮点、
// 1-u 也须在集合里（规范 11.7.13 的 clean 要求：(1-U')==U exactly）。像素不判，位置落在
// 目标中部的一条横线上。控制点的位置不进入判据，按补丁原样传过。运行时要求域段的补丁
// 常量输入签名与外壳段的补丁常量输出签名逐项一致，因此这里用同一个 HS_COUT 结构作为
// 第一个参数（内容不读）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer uav : register(u0, space0);

struct HS_COUT
{
   float tf[2] : SV_TessFactor;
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

[domain("isoline")]
DS_OUT main(HS_COUT pc, float2 dloc : SV_DomainLocation, OutputPatch<DS_IN, 2> op)
{
   DS_OUT o;
   uint idx;

   uav.InterlockedAdd(0u, 1u, idx);
   uav.Store(16u + 8u * idx, asuint(dloc.x));
   uav.Store(20u + 8u * idx, asuint(dloc.y));
   const float x = 4.0f + 56.0f * dloc.x;
   const float y = 32.5f;

   o.pos = float4(x / 32.0f - 1.0f, 1.0f - y / 32.0f, 0.0f, 1.0f);
   o.col = float4(1.0f, 0.0f, 0.0f, 1.0f);
   return o;
}

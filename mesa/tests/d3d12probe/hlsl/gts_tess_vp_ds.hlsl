// 域着色器（ds_6_0）：gts_tess_vp 的四边形域。位置对四个控制点双线性插值（每个补丁
// 覆盖整张 NDC），SV_ViewportArrayIndex 取 SV_PrimitiveID：补丁拓扑时从外壳段起
// SV_PrimitiveID 就是补丁号（D3D11.3 功能规范 11.7.9.1）。两个系统值在域段输出与
// 像素段输入的签名里落在同一寄存器（SV_Position 0、SV_ViewportArrayIndex 1）。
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
   uint vp : SV_ViewportArrayIndex;
};

[domain("quad")]
DS_OUT main(HS_COUT pc, float2 dloc : SV_DomainLocation, OutputPatch<DS_IN, 4> op, uint pid : SV_PrimitiveID)
{
   DS_OUT o;
   float4 top = lerp(op[0].pos, op[1].pos, dloc.x);
   float4 bot = lerp(op[2].pos, op[3].pos, dloc.x);

   o.pos = lerp(top, bot, dloc.y);
   o.vp = pid;
   return o;
}

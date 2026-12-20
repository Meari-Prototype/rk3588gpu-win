// 顶点着色器：POSITION 逐顶点，另读两个系统值。索引绘制时 SV_VertexID 就是索引值，
// 不含 BaseVertexLocation；SV_InstanceID 从 0 起，不含 StartInstanceLocation
// （D3D11.3 功能规范 8.16 与 8.18）。按 SV_InstanceID 把几何向右平移半个渲染目标宽，
// 即 NDC 的 1.0。两个系统值以 nointerpolation 输出，像素着色器原样写进整数渲染目标。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float3 pos : POSITION;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint2 ids : IDS;
};

VSOutput main(VSInput input, uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
   VSOutput output;
   output.pos = float4(input.pos.x + (float)iid, input.pos.y, input.pos.z, 1.0f);
   output.ids = uint2(vid, iid);
   return output;
}

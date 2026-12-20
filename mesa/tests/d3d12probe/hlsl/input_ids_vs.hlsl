// 顶点着色器（-input 的 input_ids、input_ids_dxbc 与 input_gs 的第一份管线）：点的列取
// 输入元素 COL（输入槽 0、按顶点、R32_FLOAT，第 k 项是 k），行取 ROW（输入槽 1、按实例、
// 步进率 1、R32_FLOAT，第 k 项是 k）。按顶点与按实例的取数地址里含 StartVertexLocation
// 与 StartInstanceLocation，而 SV_VertexID 与 SV_InstanceID 不含（D3D11.3 功能规范 8.16
// 与 8.18）；索引绘制时 SV_VertexID 是索引值，BaseVertexLocation 只进取数地址。渲染目标
// 16×16，像素中心在 NDC 的 ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8)。两个系统值以
// nointerpolation 输出，像素着色器原样写进 R32G32B32A32_UINT 渲染目标。
// 同一份源码由 fxc 按 vs_5_0 再编一份给 input_ids_dxbc。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float col : COL;
   float row : ROW;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 ids : IDS;
};

VSOutput main(VSInput input, uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
   VSOutput output;
   output.pos = float4((input.col + 0.5f) / 8.0f - 1.0f, 1.0f - (input.row + 0.5f) / 8.0f, 0.0f, 1.0f);
   output.ids = uint4(vid, iid, 1, 0);
   return output;
}

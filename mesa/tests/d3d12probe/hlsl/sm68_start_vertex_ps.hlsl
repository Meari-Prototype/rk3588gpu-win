// -sm6 的 sm68_start_vertex_ps：把顶点着色器给的 SV_StartVertexLocation 与
// SV_StartInstanceLocation 写进 R32G32_UINT 渲染目标。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct V_OUT
{
   float4 p : SV_Position;
   nointerpolation uint2 v : V;
};

uint2 main(V_OUT input) : SV_Target
{
   return input.v;
}

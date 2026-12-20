// -sm6 的 sm68_start_vertex_vs：满屏三角形，输出 SV_StartVertexLocation 与
// SV_StartInstanceLocation，以 nointerpolation 交给像素着色器。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// SV_VertexID 对索引绘制是索引值，不含 BaseVertexLocation。第二次绘制按本项的输入用
// 索引 2、3、4，所以三个角按 vid % 3 取；两次绘制的三角形覆盖同一张渲染目标。
struct V_OUT
{
   float4 p : SV_Position;
   nointerpolation uint2 v : V;
};

V_OUT main(uint vid : SV_VertexID, int start_vertex : SV_StartVertexLocation,
           uint start_instance : SV_StartInstanceLocation)
{
   const uint k = vid % 3u;
   V_OUT o;

   o.p = float4(k == 1u ? 3.0f : -1.0f, k == 2u ? 3.0f : -1.0f, 0.0f, 1.0f);
   o.v = uint2((uint)start_vertex, start_instance);
   return o;
}

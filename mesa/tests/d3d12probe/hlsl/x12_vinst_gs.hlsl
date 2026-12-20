// 几何着色器（gs_6_1）：vinst_gs 用。输入是覆盖整张的三角形（x12_vinst_full_vs），
// 按 SV_ViewID 把 x 压到一半宽再平移：视图 0 放进左半、视图 1 放进右半，y 不变。
// 视图实例化要求着色器模型 6.1，本份按 gs_6_1 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct X12GsIn
{
   float4 pos : SV_Position;
};

struct X12GsOut
{
   float4 pos : SV_Position;
};

[maxvertexcount(3)]
void main(triangle X12GsIn input[3], uint vid : SV_ViewID, inout TriangleStream<X12GsOut> stream)
{
   const float offset = (vid == 0u) ? -0.5f : 0.5f;
   X12GsOut o;

   for (uint i = 0; i < 3; i++) {
      o.pos = float4(input[i].pos.x * 0.5f + offset, input[i].pos.y, input[i].pos.z, input[i].pos.w);
      stream.Append(o);
   }
   stream.RestartStrip();
}

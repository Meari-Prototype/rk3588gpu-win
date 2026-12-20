// 几何着色器（gs_6_0）：gts_tess_gs 的直通几何段。三角形原样输出，颜色按几何输入的
// SV_PrimitiveID 取：前一段是域段时它是补丁号（D3D11.3 功能规范 11.7.9.1），
// R = (pid % 3) * 0.25 + 0.25。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GS_IN
{
   float4 pos : SV_Position;
};
struct GS_OUT
{
   float4 pos : SV_Position;
   float4 col : COLOR0;
};

[maxvertexcount(3)]
void main(triangle GS_IN input[3], inout TriangleStream<GS_OUT> stream, uint pid : SV_PrimitiveID)
{
   GS_OUT o;

   o.col = float4((float)(pid % 3u) * 0.25f + 0.25f, 0.0f, 0.0f, 1.0f);
   [unroll]
   for (int i = 0; i < 3; i++)
   {
      o.pos = input[i].pos;
      stream.Append(o);
   }
   stream.RestartStrip();
}

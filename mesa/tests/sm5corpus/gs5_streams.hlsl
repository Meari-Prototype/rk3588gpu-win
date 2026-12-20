// fxc: /T gs_5_0 /E main
// 两个点流：同一批顶点分别写到流 0 与流 1，覆盖 dcl_stream 与 emit_stream。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct VS_OUT
{
    float4 pos : SV_Position;
};

struct GS_OUT
{
    float4 pos : SV_Position;
};

[maxvertexcount(2)]
void main(point VS_OUT pin[1], inout PointStream<GS_OUT> s0,
          inout PointStream<GS_OUT> s1)
{
    GS_OUT o;
    o.pos = pin[0].pos;
    s0.Append(o);
    o.pos = pin[0].pos + float4(0, 1, 0, 0);
    s1.Append(o);
}

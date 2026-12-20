// fxc: /T gs_5_0 /E main
// 三角形流的 RestartStrip：写完一圈后带流号重开，覆盖 cut_stream。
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

[maxvertexcount(4)]
void main(triangle VS_OUT pin[3], inout TriangleStream<GS_OUT> s)
{
    GS_OUT o;
    for (uint i = 0; i < 3; i++)
    {
        o.pos = pin[i].pos;
        s.Append(o);
    }
    s.RestartStrip();
    o.pos = (pin[0].pos + pin[1].pos + pin[2].pos) * 0.25f;
    s.Append(o);
}

// fxc: /T gs_5_0 /E main
// 几何着色器 5.0 的实例数：[instance(4)] 与 SV_GSInstanceID 写进点位置。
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

[maxvertexcount(1)]
[instance(4)]
void main(point VS_OUT pin[1], uint iid : SV_GSInstanceID,
          inout PointStream<GS_OUT> s0)
{
    GS_OUT o;
    o.pos = pin[0].pos + float4((float)iid, 0, 0, 0);
    s0.Append(o);
}

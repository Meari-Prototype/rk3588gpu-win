// fxc: /T hs_5_0 /E main
// 三角域外壳：三个边因子占 o0.x..o2.x、内部因子占 o3.x，四个 float3 补丁常量
// 被 fxc 打包到 o0.yzw..o3.yzw，由一个分叉阶段按实例号带下标写
// （dcl_indexrange o0.yzw 4）。与 DXSDK PNTriangles11 外壳常量函数的打包相同。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct VsOut { float3 pos : POSITION; float3 nrm : NORMAL; };
struct HsOut { float3 pos : POSITION; };
struct PatchOut {
    float edge[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
    float3 b210 : POSITION3;
    float3 b120 : POSITION4;
    float3 b021 : POSITION5;
    float3 b012 : POSITION6;
};
cbuffer cb : register(b0) { float4 scale; };

float3 edge_point(float3 a, float3 b, float3 n)
{
    return (2 * a + b - dot(b - a, n) * n) / 3;
}

PatchOut pc(InputPatch<VsOut, 3> p)
{
    PatchOut o;
    o.edge[0] = scale.x;
    o.edge[1] = scale.x;
    o.edge[2] = scale.x;
    o.inside = scale.y;
    o.b210 = edge_point(p[0].pos, p[1].pos, p[0].nrm);
    o.b120 = edge_point(p[1].pos, p[0].pos, p[1].nrm);
    o.b021 = edge_point(p[1].pos, p[2].pos, p[1].nrm);
    o.b012 = edge_point(p[2].pos, p[1].pos, p[2].nrm);
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("pc")]
HsOut main(InputPatch<VsOut, 3> p, uint id : SV_OutputControlPointID)
{
    HsOut o;
    o.pos = p[id].pos;
    return o;
}

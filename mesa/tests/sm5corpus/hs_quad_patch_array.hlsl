// fxc: /T hs_5_0 /E main
// 四边形域外壳：六个因子占 o0.x..o5.x，补丁常量 float 数组占 o6.x..o13.x。
// fxc 把数组拆成两个分叉阶段，按实例号带下标写：第一个阶段声明 o6、o8、
// o10、o12，范围却是 dcl_indexrange o6.x 7，中间的 o7、o9、o11 由第二个阶段
// 声明。与 DXSDK SubD11 外壳 SubDToBezierHS4444 的补丁常量写法相同（那里是
// 范围 o14.x 6，阶段只声明 o14 与 o17..o19）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct VsOut { float4 pos : POSITION; };
struct HsOut { float4 pos : POSITION; };
struct PatchOut {
    float edge[4] : SV_TessFactor;
    float inside[2] : SV_InsideTessFactor;
    float t[8] : TANGENT;
};
cbuffer cb : register(b0) { float4 scale; };

PatchOut pc(InputPatch<VsOut, 4> p)
{
    PatchOut o;
    [unroll] for (uint i = 0; i < 4; i++)
        o.edge[i] = scale.x;
    o.inside[0] = scale.y;
    o.inside[1] = scale.y;
    [unroll] for (uint j = 0; j < 8; j++)
        o.t[j] = p[j / 2].pos[j % 2] * scale.z;
    return o;
}

[domain("quad")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("pc")]
HsOut main(InputPatch<VsOut, 4> p, uint id : SV_OutputControlPointID)
{
    HsOut o;
    o.pos = p[id].pos;
    return o;
}

// fxc: /T cs_4_0 /E main
// cs_4_0：结构化缓冲读、唯一的 u0 结构化写、组共享内存与组内同步。与 DXSDK
// NBodyGravityCS11 的 CSMain 同一种分块累加写法（11_0 设备照样收 cs_4_0）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct Body { float4 pos; };
StructuredBuffer<Body> src : register(t0);
RWStructuredBuffer<Body> dst : register(u0);
cbuffer cb : register(b0) { uint4 count; };
groupshared float4 tile[64];

[numthreads(64, 1, 1)]
void main(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uint3 dtid : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
    float4 me = src[dtid.x].pos;
    float4 acc = 0;
    for (uint t = 0; t < count.y; t++) {
        tile[gi] = src[t * 64 + tid.x].pos;
        GroupMemoryBarrierWithGroupSync();
        [unroll] for (uint k = 0; k < 8; k++)
            acc += tile[k] - me;
        GroupMemoryBarrierWithGroupSync();
    }
    dst[dtid.x].pos = me + acc * (1.0 / 64);
}

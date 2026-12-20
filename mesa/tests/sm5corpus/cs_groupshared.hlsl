// fxc: /T cs_5_0 /E main
// groupshared 与 GroupMemoryBarrierWithGroupSync：dcl_tgsm_structured、sync_g_t。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
groupshared uint tile[64];
RWStructuredBuffer<uint> outbuf : register(u0);
[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
    tile[gtid.x] = tid.x;
    GroupMemoryBarrierWithGroupSync();
    outbuf[tid.x] = tile[63 - gtid.x];
}

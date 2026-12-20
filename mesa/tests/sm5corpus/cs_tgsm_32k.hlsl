// fxc: /T cs_5_0 /E main
// 32 KiB 组内共享内存：8192 个 uint，发给同组的下一个线程。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
groupshared uint big[8192];
RWStructuredBuffer<uint> outbuf : register(u0);
[numthreads(1024, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
    big[gtid.x] = tid.x;
    GroupMemoryBarrierWithGroupSync();
    outbuf[tid.x] = big[(gtid.x + 1) & 8191];
}

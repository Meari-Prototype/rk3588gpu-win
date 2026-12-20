// fxc: /T cs_5_0 /E main
// 组内共享内存上的原子。fxc 实际编出：前 6 条不用原值（atomic_iadd/umin/
// umax/and/or/xor），另有 3 条 imm_atomic_*（exchange、compare_exchange 与有符号
// 最大，因为非 imm 形式不存在或被优化）；后 10 条把原值写进结果缓冲（imm_atomic_*）。
// 有符号的 groupshared int 覆盖 imin/imax。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
groupshared uint s[8];
groupshared int si[4];
RWStructuredBuffer<uint> outbuf : register(u0);
[numthreads(8, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    uint orig;
    uint r0, r1, r2, r3, r4, r5, r6, r7;
    int iorig, ir0, ir1;

    s[tid.x] = 0;
    si[tid.x & 3] = 0;
    GroupMemoryBarrierWithGroupSync();

    InterlockedAdd(s[0], 1u, orig);
    InterlockedMin(s[1], 2u, orig);
    InterlockedMax(s[2], 3u, orig);
    InterlockedAnd(s[3], 0xFu, orig);
    InterlockedOr(s[4], 0xF0u, orig);
    InterlockedXor(s[5], 0xFFu, orig);
    InterlockedExchange(s[6], 7u, orig);
    InterlockedCompareExchange(s[7], 8u, 9u, orig);
    InterlockedMin(si[0], (int)tid.x - 2, iorig);
    InterlockedMax(si[1], (int)tid.x - 3, iorig);

    InterlockedAdd(s[0], 1u, r0);
    InterlockedMin(s[1], 2u, r1);
    InterlockedMax(s[2], 3u, r2);
    InterlockedAnd(s[3], 0xFu, r3);
    InterlockedOr(s[4], 0xF0u, r4);
    InterlockedXor(s[5], 0xFFu, r5);
    InterlockedExchange(s[6], 7u, r6);
    InterlockedCompareExchange(s[7], 8u, 9u, r7);
    InterlockedMin(si[2], -4, ir0);
    InterlockedMax(si[3], -5, ir1);

    GroupMemoryBarrierWithGroupSync();
    if (tid.x == 0) {
        outbuf[0] = r0; outbuf[1] = r1; outbuf[2] = r2; outbuf[3] = r3;
        outbuf[4] = r4; outbuf[5] = r5; outbuf[6] = r6; outbuf[7] = r7;
        outbuf[8] = (uint)ir0; outbuf[9] = (uint)ir1; outbuf[10] = orig;
        outbuf[11] = (uint)iorig;
    }
}

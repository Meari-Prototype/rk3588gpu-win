// fxc: /T cs_5_0 /E main
// 不带返回值的原子：原值不使用，fxc 编成 atomic_*（没有 atomic_exch，
// exchange 只有 imm_atomic_exch）。补 cs_atomics 没覆盖的原始缓冲与有符号目标。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWByteAddressBuffer raw : register(u0);
RWStructuredBuffer<int> ibuf : register(u1);
RWTexture2D<int> itex : register(u2);
[numthreads(4, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    uint orig;
    int iorig;

    raw.InterlockedAdd(0, 1u, orig);
    raw.InterlockedMin(4, 2u, orig);
    raw.InterlockedMax(8, 3u, orig);
    raw.InterlockedAnd(12, 0xFu, orig);
    raw.InterlockedOr(16, 0xF0u, orig);
    raw.InterlockedXor(20, 0xFFu, orig);
    raw.InterlockedExchange(24, 7u, orig);
    raw.InterlockedCompareExchange(28, 8u, 9u, orig);

    InterlockedMin(ibuf[0], -2, iorig);
    InterlockedMax(ibuf[1], -3, iorig);
    InterlockedMin(itex[int2(0, 0)], -4, iorig);
    InterlockedMax(itex[int2(1, 0)], -5, iorig);
}

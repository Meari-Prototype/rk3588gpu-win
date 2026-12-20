// fxc: /T cs_5_0 /E main
// 缓冲与 R32 纹理上的原子操作：add/min/max/and/or/xor/exchange/compare_exchange。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWStructuredBuffer<uint> buf : register(u0);
RWTexture2D<uint> tex : register(u1);
[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    uint orig;
    InterlockedAdd(buf[0], 1u, orig);
    InterlockedMin(buf[1], 2u, orig);
    InterlockedMax(buf[2], 3u, orig);
    InterlockedAnd(buf[3], 0xFu, orig);
    InterlockedOr(buf[4], 0xF0u, orig);
    InterlockedXor(buf[5], 0xFFu, orig);
    InterlockedExchange(buf[6], 7u, orig);
    InterlockedCompareExchange(buf[7], 8u, 9u, orig);
    InterlockedAdd(tex[uint2(0, 0)], 1u, orig);
    InterlockedExchange(tex[uint2(1, 0)], 2u, orig);
    InterlockedCompareExchange(tex[uint2(2, 0)], 3u, 4u, orig);
    InterlockedMin(tex[uint2(3, 0)], 4u, orig);
    InterlockedMax(tex[uint2(4, 0)], 5u, orig);
    InterlockedAnd(tex[uint2(5, 0)], 6u, orig);
    InterlockedOr(tex[uint2(6, 0)], 7u, orig);
    InterlockedXor(tex[uint2(7, 0)], 8u, orig);
    InterlockedCompareExchange(tex[uint2(8, 0)], 9u, 10u, orig);
}

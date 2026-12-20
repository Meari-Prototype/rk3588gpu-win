// fxc: /T cs_5_0 /E main
// 带返回值的原子：把原值写进结果缓冲，强制 fxc 编出 imm_atomic_*。
// 目标四种：RWByteAddressBuffer、RWStructuredBuffer<uint>、RWTexture2D<uint>、
// 以及有符号的 RWStructuredBuffer<int> 与 RWTexture2D<int>（imax/imin）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWByteAddressBuffer raw : register(u0);
RWStructuredBuffer<uint> buf : register(u1);
RWTexture2D<uint> tex : register(u2);
RWStructuredBuffer<int> ibuf : register(u3);
RWTexture2D<int> itex : register(u4);
RWStructuredBuffer<uint> outbuf : register(u5);
[numthreads(4, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    uint r0, r1, r2, r3, r4, r5, r6, r7;
    uint r8, r9, r10, r11, r12, r13, r14, r15;
    uint r16, r17, r18, r19, r20;
    uint r21, r22, r23;
    int i0, i1, i2, i3, i4;

    raw.InterlockedAdd(0, 1u, r0);
    raw.InterlockedMin(4, 2u, r1);
    raw.InterlockedMax(8, 3u, r2);
    raw.InterlockedAnd(12, 0xFu, r3);
    raw.InterlockedOr(16, 0xF0u, r4);
    raw.InterlockedXor(20, 0xFFu, r5);
    raw.InterlockedExchange(24, 7u, r6);
    raw.InterlockedCompareExchange(28, 8u, 9u, r7);

    InterlockedAdd(buf[0], 1u, r8);
    InterlockedMin(buf[1], 2u, r9);
    InterlockedMax(buf[2], 3u, r10);
    InterlockedAnd(buf[3], 0xFu, r11);
    InterlockedOr(buf[4], 0xF0u, r12);
    InterlockedXor(buf[5], 0xFFu, r13);
    InterlockedExchange(buf[6], 7u, r14);
    InterlockedCompareExchange(buf[7], 8u, 9u, r15);

    InterlockedAdd(tex[uint2(0, 0)], 1u, r16);
    InterlockedMin(tex[uint2(1, 0)], 2u, r17);
    InterlockedMax(tex[uint2(2, 0)], 3u, r18);
    InterlockedAnd(tex[uint2(3, 0)], 0xFu, r19);
    InterlockedOr(tex[uint2(4, 0)], 0xF0u, r20);
    InterlockedXor(tex[uint2(5, 0)], 0xFFu, r21);
    InterlockedExchange(tex[uint2(6, 0)], 7u, r22);
    InterlockedCompareExchange(tex[uint2(7, 0)], 8u, 9u, r23);

    InterlockedMin(ibuf[0], -2, i0);
    InterlockedMax(ibuf[1], -3, i1);
    InterlockedMin(itex[int2(0, 0)], -4, i2);
    InterlockedMax(itex[int2(1, 0)], -5, i3);
    InterlockedAdd(itex[int2(2, 0)], -6, i4);

    if (tid.x == 0) {
        outbuf[0] = r0; outbuf[1] = r1; outbuf[2] = r2; outbuf[3] = r3;
        outbuf[4] = r4; outbuf[5] = r5; outbuf[6] = r6; outbuf[7] = r7;
        outbuf[8] = r8; outbuf[9] = r9; outbuf[10] = r10; outbuf[11] = r11;
        outbuf[12] = r12; outbuf[13] = r13; outbuf[14] = r14; outbuf[15] = r15;
        outbuf[16] = r16; outbuf[17] = r17; outbuf[18] = r18; outbuf[19] = r19;
        outbuf[20] = r20; outbuf[21] = r21; outbuf[22] = r22; outbuf[23] = r23;
        outbuf[24] = (uint)i0; outbuf[25] = (uint)i1;
        outbuf[26] = (uint)i2; outbuf[27] = (uint)i3; outbuf[28] = (uint)i4;
    }
}

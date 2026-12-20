// fxc: /T ps_5_0 /E main
// 位域提取与插入：fxc 把这两种位运算编成 ubfe 与 bfi。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
uint4 main(float4 p : SV_Position) : SV_Target
{
    uint x = asuint(p.x);
    uint y = asuint(p.y);
    uint off = asuint(p.z) & 7u;
    uint wid = (asuint(p.w) & 7u) + 1u;
    uint extracted = (x >> off) & ((1u << wid) - 1u);
    uint inserted = (y << off) | (x & ~(((1u << wid) - 1u) << off));
    return uint4(extracted, inserted, 0, 1);
}

// fxc: /T ps_5_0 /E main
// countbits、firstbithigh（无符号与有符号）、firstbitlow、reversebits。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
uint4 main(float4 p : SV_Position) : SV_Target
{
    uint x = asuint(p.x);
    uint y = asuint(p.y);
    uint a = countbits(x) + firstbithigh(x) + firstbitlow(y);
    int s = asint(p.z);
    int d = firstbithigh(s);
    return uint4(a, (uint)d, reversebits(y), 0);
}

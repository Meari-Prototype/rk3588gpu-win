// fxc: /T ps_5_0 /E main
// msad4：参考值 4 字节、源值 2 字节、累加值 4 个分量。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
uint4 main(float4 p : SV_Position) : SV_Target
{
    uint4 acc = uint4(1, 2, 3, 4);
    uint2 src = uint2(asuint(p.x), asuint(p.y));
    return msad4(asuint(p.z), src, acc);
}

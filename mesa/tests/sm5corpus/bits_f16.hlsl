// fxc: /T ps_5_0 /E main
// f32tof16 与 f16tof32 的往返。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
uint4 main(float4 p : SV_Position) : SV_Target
{
    uint h = f32tof16(p.x);
    float f = f16tof32(h);
    uint g = f32tof16(p.y + f);
    return uint4(h, asuint(f), g, 0);
}

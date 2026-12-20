// fxc: /T cs_5_0 /E main
// RWTexture2D<float4> 与 RWTexture3D<uint> 的写入：store_uav_typed 的两种维度。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWTexture2D<float4> tex2d : register(u1);
RWTexture3D<uint> tex3d : register(u2);
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    tex2d[tid.xy] = float4(tid, 1);
    tex3d[uint3(tid.xy, 0)] = tid.x + tid.y;
}

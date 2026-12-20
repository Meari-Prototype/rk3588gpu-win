// fxc: /T ps_5_0 /E main
// 像素阶段写 RWTexture2D：dcl_uav_typed_texture2d 与 store_uav_typed。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWTexture2D<float4> uav : register(u1);
float4 main(float4 p : SV_Position) : SV_Target
{
    uav[uint2(0, 1)] = p * 2.0;
    return p;
}

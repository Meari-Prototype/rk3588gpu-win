// fxc: /T ps_5_0 /E main
// 像素阶段读有类型 UAV：RWTexture2D<float4>.Load 编成 ld_uav_typed。
// 像素阶段的 u# 与输出寄存器同名空间，u0 撞 o0，所以绑到 u1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWTexture2D<float4> uav : register(u1);
float4 main(float4 p : SV_Position) : SV_Target
{
    return uav.Load(int2(1, 2)) + p;
}
